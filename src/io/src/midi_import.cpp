// SPDX-License-Identifier: AGPL-3.0-or-later
// MIDI import (ADR-0009): Standard MIDI Files into the notation model.
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/mix_parameter_facts.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/io/midi.hpp>

#include "archive.hpp"
#include "import_budget.hpp"
#include "import_finish.hpp"
#include "import_sends.hpp"
#include "key_index.hpp"
#include "midi_beat.hpp"
#include "midi_shared.hpp"
#include "mix_settling.hpp"
#include "parallel.hpp"
#include "pedal_marks.hpp"
#include "smf.hpp"
#include "tempo_settling.hpp"
#include "warnings.hpp"

#include <algorithm>
#include <array>
#include <bitset>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>

namespace ghostnote::io {

namespace {

using core::Beat;
using core::Duration;
using core::Fraction;
using core::KeySignature;
using core::Note;
using core::NoteValue;
using core::Pitch;
using core::Song;
using core::Syllable;
using core::TimeSignature;
using core::Tuplet;
using detail::MidiEvent;
using detail::MidiFile;
using detail::Warnings;

// ---- Gathering events -------------------------------------------------------

struct RawNote {
    std::int64_t start = 0;
    std::int64_t end = 0;
    int key = 0;
    std::int16_t velocity = 0;
    std::int8_t string = 0; // the string it is played on, 0 for none (ADR-0257)
    core::HatPedal pedal{}; // of a hi-hat (ADR-0508)
    std::uint8_t palm = 0;  // controller 21 as it is struck (ADR-0523)
};

// A syllable on the note it starts with (ADR-0084): where the note starts and
// its key, which picks the staff of a keyboard.
struct SungSyllable {
    std::int64_t start = 0;
    int key = 0;
    Syllable syllable{};
};

// The sustain pedal of a channel down (controller 64 at 64 or more) from a
// tick to a later one (ADR-0092).
struct Pedalling {
    std::int64_t down = 0;
    std::int64_t up = 0;
};

// A channel's volume (controller 7), pan (10), reverb send (91) or program set
// after its first note (ADR-0191, ADR-0208, ADR-0456).
struct MixControl {
    std::int64_t tick = 0;
    core::MixParameter parameter = core::MixParameter::Volume;
    int value = 0;
};

// The notes of one channel of one MIDI track: one Ghostnote track. Or the
// notes of a guitar's channels, one a string, with its strings' tuning
// (ADR-0257).
struct Source {
    int channel = 0;
    std::string trackName{};
    std::string instrumentName{};
    std::optional<int> program{};
    std::optional<int> volume{}; // controller 7 before the first note
    std::optional<int> pan{};    // controller 10 before the first note
    std::optional<int> reverb{}; // controller 91 before the first note (ADR-0347)
    bool chorus = false;         // controller 93 above 0 at any time
    std::vector<RawNote> notes{};
    std::vector<SungSyllable> lyrics{};   // by start
    std::vector<Pedalling> pedals{};      // by tick
    std::vector<MixControl> before{};     // volume, pan, reverb send and program before that note
    std::vector<MixControl> mix{};        // those after it, by tick
    std::optional<core::Tuning> tuning{}; // a guitar's channels, one a string
    int capo = 0;
    std::vector<std::pair<std::int64_t, core::Tuning>> retunings{}; // by tick
    bool setupOnly = false; // a channel set up but not played: no track of its own
};

// A controller's value as the model holds it: volume / 127; pan with 64 the
// centre, 1 (or 0) hard left and 127 hard right; a send is its controller / 127
// (a level, ADR-0347); in the parameter's range (core::mixParameterFacts()). A
// program is itself.
double mixValueOf(core::MixParameter parameter, int value) {
    const core::MixParameterFacts& row = core::mixParameterFacts(parameter);
    if (row.role == core::MixRole::Sound) {
        return static_cast<double>(value);
    }
    const double raw = parameter == core::MixParameter::Pan ? static_cast<double>(value - 64) / 63.0
                                                            : static_cast<double>(value) / 127.0;
    return std::clamp(raw, row.low, row.high);
}

template <typename T>
struct Timed {
    std::int64_t tick = 0;
    T value{};
};

// The Lyric events of one MIDI track and the sources of its channels.
struct LyricLine {
    std::vector<Timed<std::string>> events{};
    std::size_t firstSource = 0;
    std::size_t endSource = 0;
};

struct Gathered {
    std::string title{};
    std::string copyright{};
    std::vector<Timed<TimeSignature>> times{};
    std::vector<Timed<KeySignature>> keys{};
    std::vector<Timed<long long>> tempos{};    // microseconds per quarter note
    std::vector<Timed<std::string>> markers{}; // sections (ADR-0062)
    std::vector<Source> sources{};
    std::vector<LyricLine> lyrics{};
    std::vector<LyricLine> texts{};     // text events, the words of a karaoke file
    std::vector<std::string> karaoke{}; // its "@T" lines: title, artist...
    std::int64_t end = 0;               // last tick of any track
    std::int64_t lastStart = 0;         // where the last note starts
};

void readMeta(const MidiEvent& event, Gathered& out, std::string& trackName,
              std::string& instrumentName, std::vector<Timed<std::string>>& lyrics,
              std::vector<Timed<std::string>>& texts, Warnings& warnings) {
    const std::string& p = event.payload;
    const auto byteAt = [&p](std::size_t i) {
        return static_cast<std::uint8_t>(p[i]);
    };
    switch (event.type) {
    case detail::kMetaTrackName:
        if (trackName.empty()) {
            trackName.assign(p);
        }
        break;
    case detail::kMetaInstrumentName:
        if (instrumentName.empty()) {
            instrumentName.assign(p);
        }
        break;
    case detail::kMetaCopyright:
        if (out.copyright.empty()) {
            out.copyright.assign(p);
        }
        break;
    case detail::kMetaLyric:
        lyrics.push_back({event.tick, std::string(p)});
        break;
    case detail::kMetaText:
        texts.push_back({event.tick, std::string(p)});
        break;
    case detail::kMetaMarker:
        out.markers.push_back({event.tick, std::string(p)});
        break;
    case detail::kMetaTempo:
        if (p.size() >= 3) {
            const long long micros = (static_cast<long long>(byteAt(0)) << 16) |
                                     (static_cast<long long>(byteAt(1)) << 8) | byteAt(2);
            if (micros > 0) {
                out.tempos.push_back({event.tick, micros});
            }
        }
        break;
    case detail::kMetaTimeSignature:
        if (p.size() >= 2) {
            const int numerator = byteAt(0);
            const int power = byteAt(1);
            if (numerator >= 1 && numerator <= TimeSignature::kMaxNumerator && power <= 6) {
                out.times.push_back({event.tick, TimeSignature(numerator, 1 << power)});
            } else {
                warnings.add("", "unsupported time signatures dropped");
            }
        }
        break;
    case detail::kMetaKeySignature:
        if (p.size() >= 2) {
            const int fifths = static_cast<std::int8_t>(byteAt(0));
            if (fifths >= -KeySignature::kMaxFifths && fifths <= KeySignature::kMaxFifths) {
                out.keys.push_back(
                    {event.tick, KeySignature(fifths, byteAt(1) == 1 ? core::KeyMode::Minor
                                                                     : core::KeyMode::Major)});
            }
        }
        break;
    default:
        break;
    }
}

/// A karaoke file (.kar: a text event "@KMIDI KARAOKE FILE") keeps its words
/// in text events, after a header of "@" lines whose "@T" lines are its title,
/// artist and more. Its words are the lyrics unless the file has Lyric events.
void readKaraoke(Gathered& out) {
    const auto header = [](const Timed<std::string>& text) {
        return text.value.starts_with('@');
    };
    const bool karaoke = std::ranges::any_of(out.texts, [](const LyricLine& line) {
        return std::ranges::any_of(line.events, [](const Timed<std::string>& text) {
            return text.value.starts_with("@K");
        });
    });
    if (!karaoke) {
        return;
    }
    for (LyricLine& line : out.texts) {
        for (const Timed<std::string>& text : line.events) {
            if (text.value.starts_with("@T")) {
                out.karaoke.push_back(text.value.substr(2));
            }
        }
        std::erase_if(line.events, header);
        if (out.lyrics.empty() && !line.events.empty()) {
            out.lyrics.push_back(std::move(line));
        }
    }
}

// ---- A channel a string (ADR-0257) --------------------------------------------

// A tuning a text event names, as Ghostnote's MIDI export writes it:
// "tuning: E2 A2 D3 G3 B3 E4", perhaps with ", capo 2".
struct NamedTuning {
    core::Tuning tuning = core::Tuning::standardGuitar();
    int capo = 0;
};

std::optional<NamedTuning> readTuningText(std::string_view text) {
    constexpr std::string_view kWord = "tuning:";
    if (text.size() < kWord.size() ||
        !std::ranges::equal(text.substr(0, kWord.size()), kWord, {}, [](char c) {
            return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
        })) {
        return std::nullopt;
    }
    text.remove_prefix(kWord.size());
    int capo = 0;
    if (const std::size_t comma = text.find(','); comma != std::string_view::npos) {
        std::string_view rest = text.substr(comma + 1);
        while (!rest.empty() && rest.front() == ' ') {
            rest.remove_prefix(1);
        }
        constexpr std::string_view kCapo = "capo ";
        if (!rest.starts_with(kCapo)) {
            return std::nullopt;
        }
        rest.remove_prefix(kCapo.size());
        const char* end = rest.data() + rest.size();
        const auto [stop, error] = std::from_chars(rest.data(), end, capo);
        if (error != std::errc{} || stop != end || capo < 0 || capo > core::Tuning::kMaxFret) {
            return std::nullopt;
        }
        text = text.substr(0, comma);
    }
    const std::optional<core::Tuning> tuning = core::Tuning::parse(text);
    if (!tuning) {
        return std::nullopt;
    }
    return NamedTuning{.tuning = *tuning, .capo = capo};
}

// The channel after `channel` among those that are no drums'.
constexpr int nextPitchedChannel(int channel) {
    return channel + 1 == detail::kPercussionChannel ? channel + 2 : channel + 1;
}

constexpr bool isBassProgram(int program) {
    return program >= 32 && program <= 39;
}

// The tunings strings may be in, in the order they are tried: the basses' for
// a bass's program, the guitars' for any other.
const std::vector<core::Tuning>& tuningsToTry(bool bass) {
    static const auto tunings = [] {
        std::array<std::vector<core::Tuning>, 2> found;
        for (const std::string_view name : core::Tuning::presetNames()) {
            const bool basses = name.starts_with("bass");
            if (basses || name.starts_with("guitar")) {
                found[basses ? 1 : 0].push_back(*core::Tuning::preset(name));
            }
        }
        return found;
    }();
    return tunings[bass ? 1 : 0];
}

// The frets a guitar's notes are looked for on: a 24-fret neck.
constexpr int kFretsToFit = 24;

// Whether a channel's notes, sorted by start, sound one at a time, as a
// string's do: each note but the last may last into the next by a 32nd note.
bool soundsAlone(const std::vector<RawNote>& notes, int division) {
    const std::int64_t leeway = std::max(1, division / 8);
    std::int64_t heard = 0; // until where the notes so far sound
    for (const RawNote& note : notes) {
        if (heard - note.start > leeway) {
            return false;
        }
        heard = std::max(heard, note.end);
    }
    return true;
}

// The strings the channels of `run` are, in channel order: string `first + 1`
// for the first channel. None when they are no strings.
struct Strung {
    core::Tuning tuning;
    int first = 0;
};

// The last value `controls`, by tick, set `parameter` to up to `tick`.
std::optional<int> settingAt(const std::vector<MixControl>& controls, core::MixParameter parameter,
                             std::int64_t tick) {
    std::optional<int> value;
    for (const MixControl& control : controls) {
        if (control.tick > tick) {
            break;
        }
        if (control.parameter == parameter) {
            value = control.value;
        }
    }
    return value;
}

// Where the first note of `source` starts, past every tick without notes.
std::int64_t startOf(const Source& source) {
    return source.notes.empty() ? std::numeric_limits<std::int64_t>::max()
                                : source.notes.front().start;
}

// What the strings of `run` are set to when the first of them sounds. A change
// made later is sent to all of them, and a string still silent then has it
// before its own first note (`own`): that counts only when none was set before
// and none that sounded was told of a change.
std::optional<int> settingOfStrings(const std::vector<Source>& sources,
                                    std::span<const std::size_t> run, core::MixParameter parameter,
                                    std::optional<int> Source::* own) {
    std::int64_t start = std::numeric_limits<std::int64_t>::max();
    for (const std::size_t s : run) {
        start = std::min(start, startOf(sources[s]));
    }
    for (const std::size_t s : run) {
        if (const std::optional<int> value = settingAt(sources[s].before, parameter, start)) {
            return value;
        }
    }
    std::optional<int> late;
    for (const std::size_t s : run) {
        if (std::ranges::contains(sources[s].mix, parameter, &MixControl::parameter)) {
            return std::nullopt;
        }
        if (!late) {
            late = sources[s].*own;
        }
    }
    return late;
}

// Whether two channels have different programs once both have sounded.
bool programsDiffer(const Source& a, const Source& b) {
    const std::int64_t both = std::max(startOf(a), startOf(b));
    const auto programOf = [both](const Source& source) {
        const std::optional<int> later = settingAt(source.mix, core::MixParameter::Program, both);
        return later ? later : source.program;
    };
    return a.program && b.program && programOf(a) != programOf(b);
}

// Finds the tuning in which every channel's notes lie on its string, the
// first channel string 1 or a lower one: of those that fit, the one whose
// strings' lowest notes are played lowest on the neck, the first tried of
// equals. A run is strings only with enough channels of notes, each
// sounding one note at a time.
std::optional<Strung> strungAs(const std::vector<Source>& sources, std::span<const std::size_t> run,
                               int division) {
    const std::optional<int> program =
        settingOfStrings(sources, run, core::MixParameter::Program, &Source::program);
    if (program && (*program < 24 || *program > 39)) {
        return std::nullopt; // no guitar's or bass's program
    }
    struct Range {
        int low = 128;
        int high = -1;
    };
    std::vector<Range> ranges(run.size());
    std::size_t played = 0;
    for (std::size_t i = 0; i < run.size(); ++i) {
        const std::vector<RawNote>& notes = sources[run[i]].notes;
        if (notes.empty()) {
            continue;
        }
        if (!soundsAlone(notes, division)) {
            return std::nullopt;
        }
        ++played;
        for (const RawNote& note : notes) {
            ranges[i].low = std::min(ranges[i].low, note.key);
            ranges[i].high = std::max(ranges[i].high, note.key);
        }
    }
    // Without a program, four channels could be a choir's voices.
    if (played < (program ? 3U : 5U)) {
        return std::nullopt;
    }
    std::optional<Strung> best;
    int bestLowest = std::numeric_limits<int>::max();
    for (const core::Tuning& tuning : tuningsToTry(program && isBassProgram(*program))) {
        const int strings = tuning.stringCount();
        for (int first = 0; first + std::ssize(run) <= strings; ++first) {
            int lowest = 0; // the frets of each string's lowest note, added up
            bool fits = true;
            for (std::size_t i = 0; i < run.size() && fits; ++i) {
                if (ranges[i].high < 0) {
                    continue;
                }
                const int open = tuning.openString(first + static_cast<int>(i) + 1).midiNumber();
                fits = ranges[i].low >= open && ranges[i].high <= open + kFretsToFit;
                lowest += ranges[i].low - open;
            }
            if (fits && lowest < bestLowest) {
                best = Strung{.tuning = tuning, .first = first};
                bestLowest = lowest;
            }
        }
    }
    return best;
}

// One source of the channels of `run`, each note on its channel's string
// (string `strung.first + 1` for the first channel). A string sounds one note
// at a time: a note still sounding when the next on its string starts ends
// there.
Source joinStrings(std::vector<Source>& sources, std::span<const std::size_t> run,
                   const Strung& strung) {
    const auto setting = [&](core::MixParameter parameter, std::optional<int> Source::* own) {
        return settingOfStrings(sources, run, parameter, own);
    };
    Source joined{.channel = sources[run.front()].channel,
                  .program = setting(core::MixParameter::Program, &Source::program),
                  .volume = setting(core::MixParameter::Volume, &Source::volume),
                  .pan = setting(core::MixParameter::Pan, &Source::pan),
                  .reverb = setting(core::MixParameter::ReverbSend, &Source::reverb),
                  .tuning = strung.tuning};
    std::size_t notes = 0;
    for (const std::size_t s : run) {
        notes += sources[s].notes.size();
    }
    joined.notes.reserve(notes);
    for (std::size_t i = 0; i < run.size(); ++i) {
        Source& source = sources[run[i]];
        const auto string = static_cast<std::int8_t>(strung.first + static_cast<int>(i) + 1);
        for (RawNote note : source.notes) {
            note.string = string;
            joined.notes.push_back(note);
        }
        joined.chorus = joined.chorus || source.chorus;
        std::ranges::move(source.lyrics, std::back_inserter(joined.lyrics));
        std::ranges::move(source.pedals, std::back_inserter(joined.pedals));
        std::ranges::move(source.mix, std::back_inserter(joined.mix));
    }
    std::ranges::stable_sort(joined.notes, [](const RawNote& a, const RawNote& b) {
        return std::tie(a.start, a.key) < std::tie(b.start, b.key);
    });
    std::array<RawNote*, core::Tuning::kMaxStrings + 1> sounding{};
    for (RawNote& note : joined.notes) {
        RawNote*& before = sounding[static_cast<std::size_t>(note.string)];
        if (before != nullptr && before->start < note.start && before->end > note.start) {
            before->end = note.start;
        }
        before = &note;
    }
    std::ranges::stable_sort(joined.lyrics, {}, &SungSyllable::start);
    std::ranges::stable_sort(joined.mix, {}, &MixControl::tick);
    // The pedal is down while any string's channel holds it.
    std::ranges::sort(joined.pedals, {}, &Pedalling::down);
    std::vector<Pedalling> pedals;
    for (const Pedalling& pedalling : joined.pedals) {
        if (!pedals.empty() && pedalling.down <= pedals.back().up) {
            pedals.back().up = std::max(pedals.back().up, pedalling.up);
        } else {
            pedals.push_back(pedalling);
        }
    }
    joined.pedals = std::move(pedals);
    return joined;
}

// Reads the channels of one MIDI track, sources [first, end), that are a
// guitar's strings as one source (ADR-0257). A track with tuning texts is a
// guitar written by Ghostnote: its channels are the named tuning's strings,
// in order. Without them, runs of channels side by side (the drums' channel
// is passed over) with one guitar's or bass's program, or none, are strings
// when a tuning fits their notes.
void readStrings(std::vector<Source>& sources, std::size_t first,
                 const std::vector<Timed<NamedTuning>>& named, int division) {
    std::vector<std::size_t> pitched;
    for (std::size_t s = first; s < sources.size(); ++s) {
        if (sources[s].channel != detail::kPercussionChannel) {
            pitched.push_back(s);
        }
    }
    std::ranges::sort(pitched, {}, [&sources](std::size_t s) { return sources[s].channel; });
    // Runs of channels side by side, each with at most one program.
    std::vector<std::span<const std::size_t>> runs;
    std::size_t start = 0;
    const Source* programmed = nullptr; // the last of the run with a program
    for (std::size_t i = 0; i < pitched.size(); ++i) {
        const Source& source = sources[pitched[i]];
        const bool apart =
            i > start &&
            (source.channel != nextPitchedChannel(sources[pitched[i - 1]].channel) ||
             (named.empty() && programmed != nullptr && programsDiffer(*programmed, source)));
        if (apart) {
            runs.emplace_back(pitched.data() + start, i - start);
            start = i;
            programmed = nullptr;
        }
        if (source.program) {
            programmed = &source;
        }
    }
    if (start < pitched.size()) {
        runs.emplace_back(pitched.data() + start, pitched.size() - start);
    }

    std::vector<std::pair<std::span<const std::size_t>, Strung>> guitars;
    if (!named.empty()) {
        // A channel for each string of the track's starting tuning.
        const int strings = named.front().value.tuning.stringCount();
        if (runs.size() == 1 && std::ssize(runs.front()) <= strings) {
            guitars.emplace_back(runs.front(), Strung{.tuning = named.front().value.tuning});
        }
    } else {
        for (const std::span<const std::size_t> run : runs) {
            if (run.size() < 3) {
                continue;
            }
            if (const std::optional<Strung> strung = strungAs(sources, run, division)) {
                guitars.emplace_back(run, *strung);
            }
        }
    }
    if (guitars.empty()) {
        return;
    }
    // Each guitar where the first of its channels was; the rest go.
    std::vector<std::optional<std::size_t>> guitarOf(sources.size() - first);
    for (std::size_t g = 0; g < guitars.size(); ++g) {
        for (const std::size_t s : guitars[g].first) {
            guitarOf[s - first] = g;
        }
    }
    std::vector<Source> kept;
    std::vector<bool> placed(guitars.size());
    for (std::size_t s = first; s < sources.size(); ++s) {
        const std::optional<std::size_t> g = guitarOf[s - first];
        if (!g) {
            kept.push_back(std::move(sources[s]));
        } else if (!placed[*g]) {
            placed[*g] = true;
            kept.push_back(joinStrings(sources, guitars[*g].first, guitars[*g].second));
            if (!named.empty()) {
                Source& guitar = kept.back();
                guitar.capo = named.front().value.capo;
                for (std::size_t n = 1; n < named.size(); ++n) {
                    guitar.retunings.emplace_back(named[n].tick, named[n].value.tuning);
                }
            }
        }
    }
    sources.resize(first);
    std::ranges::move(kept, std::back_inserter(sources));
}

// The longest silence after a song's last note that its conductor track's end
// keeps: 256 measures of 4/4.
constexpr std::int64_t kMostEmptyQuarters = 1024;

// The keys a stick strikes a hi-hat on, closed or open: General MIDI's, those
// electronic kits send for its edge, and a sampled kit's for its bell.
bool hatKey(int key) {
    return key == 42 || key == 46 || key == 22 || key == 26 || key == 18;
}

// `struck`, a hi-hat's pedal as the stick lands, with where it goes by the end of
// the note, `end`. By less the foot only trembles.
core::HatPedal movedTo(core::HatPedal struck, core::HatPedal end) {
    constexpr int kTrembles = 8;
    if (struck.isSet() && end.isSet() && std::abs(end.value - struck.value) >= kTrembles) {
        struck.to = end.value;
    }
    return struck;
}

// The attacks of one key of a channel that wait for their note-off.
struct KeyAttacks {
    struct Attack {
        std::int64_t start = 0;
        int velocity = 0;
        core::HatPedal pedal{};
        std::uint8_t palm = 0;
    };
    std::vector<Attack> waiting{}; // oldest first
    std::size_t oldest = 0;        // those before it have ended

    // Ends the oldest attack at `end`, as the last of `notes`, with the pedal of
    // the hi-hat at `pedalThen`.
    void endOldest(std::int64_t end, int key, std::vector<RawNote>& notes,
                   core::HatPedal pedalThen) {
        const auto [start, velocity, pedal, palm] = waiting[oldest];
        if (++oldest == waiting.size()) {
            waiting.clear();
            oldest = 0;
        }
        notes.push_back(RawNote{.start = start,
                                .end = std::max(end, start),
                                .key = key,
                                .velocity = static_cast<std::int16_t>(velocity),
                                .pedal = movedTo(pedal, pedalThen),
                                .palm = palm});
    }
};

// What a program change, or a volume, pan or reverb send controller, sets.
std::optional<MixControl> controlOf(const MidiEvent& event) {
    const auto set = [&event](core::MixParameter parameter, int value) {
        return MixControl{.tick = event.tick, .parameter = parameter, .value = value};
    };
    if (event.kind() == detail::kProgramChange) {
        return set(core::MixParameter::Program, event.data[0]);
    }
    if (event.kind() != detail::kController) {
        return std::nullopt;
    }
    switch (event.data[0]) {
    case 7:
        return set(core::MixParameter::Volume, event.data[1]);
    case 10:
        return set(core::MixParameter::Pan, event.data[1]);
    case 91:
        // The reverb send. Before the channel's first note it is the track's
        // send; set later it is a change of the send during the song, which
        // core settles as it does a volume's (ADR-0347, ADR-0456).
        return set(core::MixParameter::ReverbSend, event.data[1]);
    default:
        return std::nullopt;
    }
}

// What a channel is set to in the MIDI tracks that play no note on it, by tick.
struct Setup {
    std::vector<MixControl> controls{};
    bool chorus = false;
};
using Setups = std::array<Setup, 16>;

// Read ahead of the tracks: a setup track or a reset of all sixteen channels
// says what the notes of any of them are played with.
Setups readSetups(const MidiFile& file) {
    Setups setups;
    for (std::size_t t = 0; t < file.tracks.size(); ++t) {
        Setups own;
        std::bitset<16> played;
        std::bitset<16> programmed;
        for (const MidiEvent& event : file.tracks[t].events) {
            if (!event.isChannelMessage()) {
                continue;
            }
            const auto channel = static_cast<std::size_t>(event.channel());
            if (event.kind() == detail::kNoteOn && event.data[1] > 0) {
                played.set(channel);
            } else if (const std::optional<MixControl> control = controlOf(event)) {
                own[channel].controls.push_back(*control);
                if (event.kind() == detail::kProgramChange) {
                    programmed.set(channel);
                }
            } else if (event.kind() == detail::kController && event.data[0] == 93 &&
                       event.data[1] > 0) {
                own[channel].chorus = true;
            }
        }
        // One channel with a program and no notes, alone in a track that does
        // not lead the file, is an empty track, as Ghostnote writes one: what
        // it is set to is its own.
        const bool leading = file.format != 0 && t == 0;
        const bool alone = !leading && played.none() && programmed.count() == 1;
        for (std::size_t c = 0; c < own.size(); ++c) {
            if (played[c] || (alone && programmed[c])) {
                continue;
            }
            setups[c].chorus = setups[c].chorus || own[c].chorus;
            std::ranges::move(own[c].controls, std::back_inserter(setups[c].controls));
        }
    }
    for (Setup& setup : setups) {
        std::ranges::stable_sort(setup.controls, {}, &MixControl::tick);
    }
    return setups;
}

// The volume, pan, reverb send and program `source` starts with.
void readInitial(Source& source) {
    const auto last = [&source](core::MixParameter parameter) {
        return settingAt(source.before, parameter, std::numeric_limits<std::int64_t>::max());
    };
    source.program = last(core::MixParameter::Program);
    source.volume = last(core::MixParameter::Volume);
    source.pan = last(core::MixParameter::Pan);
    source.reverb = last(core::MixParameter::ReverbSend);
}

// Gives the sources that play notes what their channels were set to elsewhere.
// What a source was set to itself before its first note wins.
void shareSetups(std::span<Source> sources, const Setups& setups) {
    for (Source& source : sources) {
        if (source.notes.empty()) {
            continue;
        }
        const Setup& setup = setups[static_cast<std::size_t>(source.channel)];
        source.chorus = source.chorus || setup.chorus;
        if (setup.controls.empty()) {
            continue;
        }
        const std::int64_t start = startOf(source);
        std::vector<MixControl> before;
        for (MixControl control : setup.controls) {
            if (control.tick > start) {
                source.mix.push_back(control);
            } else {
                control.tick = 0; // ahead of the source's own, which stay by tick
                before.push_back(control);
            }
        }
        std::ranges::copy(source.before, std::back_inserter(before));
        source.before = std::move(before);
        readInitial(source);
        std::ranges::stable_sort(source.mix, {}, &MixControl::tick);
    }
}

// Drops the channels only set up: they are no instruments.
void dropSetups(Gathered& out) {
    if (std::ranges::none_of(out.sources, &Source::setupOnly)) {
        return;
    }
    // Where each source is once those are gone, for the lines of words.
    std::vector<std::size_t> moved{0};
    moved.reserve(out.sources.size() + 1);
    for (const Source& source : out.sources) {
        moved.push_back(moved.back() + (source.setupOnly ? 0U : 1U));
    }
    for (std::vector<LyricLine>* lines : {&out.lyrics, &out.texts}) {
        for (LyricLine& line : *lines) {
            line.firstSource = moved[line.firstSource];
            line.endSource = moved[line.endSource];
        }
    }
    std::erase_if(out.sources, [](const Source& source) { return source.setupOnly; });
}

// Finishes the hi-hats that have a pedal (ADR-0508). Some electronic kits write
// it in a track without notes: those of a track that tells none take it there.
// A kit that sends 22 or 26, its edge, has the bow on 46. Each goes on the key
// of the place it is struck: 42 the tip, 46 the edge.
void placeHats(const MidiFile& file, std::vector<Source>& sources) {
    std::vector<std::pair<std::int64_t, core::HatPedal>> elsewhere; // by tick
    for (const detail::MidiTrack& track : file.tracks) {
        const auto is = [](int kind) {
            return [kind](const MidiEvent& event) {
                return event.isChannelMessage() && event.kind() == kind &&
                       event.channel() == detail::kPercussionChannel;
            };
        };
        if (std::ranges::any_of(track.events, is(detail::kNoteOn))) {
            continue;
        }
        for (const MidiEvent& event : track.events | std::views::filter(is(detail::kController))) {
            if (event.data[0] == 4) {
                elsewhere.push_back({event.tick, {static_cast<std::int8_t>(event.data[1])}});
            }
        }
    }
    std::ranges::stable_sort(elsewhere, {}, &std::pair<std::int64_t, core::HatPedal>::first);
    for (Source& source : sources) {
        if (source.channel != detail::kPercussionChannel) {
            continue;
        }
        const auto told = [](const RawNote& note) {
            return note.pedal.isSet();
        };
        if (!elsewhere.empty() && std::ranges::none_of(source.notes, told)) {
            for (RawNote& note : source.notes) {
                const auto pedalAt = [&elsewhere](std::int64_t tick) {
                    const auto after = std::ranges::upper_bound(
                        elsewhere, tick, {}, &std::pair<std::int64_t, core::HatPedal>::first);
                    return after == elsewhere.begin() ? core::HatPedal{} : std::prev(after)->second;
                };
                if (hatKey(note.key)) {
                    note.pedal = movedTo(pedalAt(note.start), pedalAt(note.end));
                }
            }
        }
        // Never off 0, the controller was set up and not played.
        if (std::ranges::none_of(source.notes, [](const RawNote& note) {
                return note.pedal.value > 0 || note.pedal.to > 0;
            })) {
            for (RawNote& note : source.notes) {
                note.pedal = {};
            }
            continue;
        }
        const auto onEdge = [](const RawNote& note) {
            return note.pedal.isSet() && (note.key == 22 || note.key == 26);
        };
        const int openKey = std::ranges::any_of(source.notes, onEdge) ? 42 : 46;
        for (RawNote& note : source.notes) {
            if (onEdge(note)) {
                note.key = 46;
            } else if (note.pedal.isSet() && note.key == 46) {
                note.key = openKey;
            }
        }
    }
}

Gathered gather(const MidiFile& file, Warnings& warnings, detail::BudgetCounter& budget) {
    Gathered out;
    bool anyNotes = false;
    std::int64_t maxSmallEmptyEnd = 0;
    std::int64_t conductorEnd = 0; // where a format 1 file's conductor track ends
    const Setups setups = readSetups(file);
    for (std::size_t t = 0; t < file.tracks.size(); ++t) {
        const detail::MidiTrack& track = file.tracks[t];
        bool trackHasNotes = false;
        std::int64_t lastTrackNoteTick = 0;
        std::string trackName;
        std::string instrumentName;
        std::vector<Timed<std::string>> lyrics;
        std::vector<Timed<std::string>> texts;
        std::array<std::optional<std::size_t>, 16> sourceOf{};
        std::vector<KeyAttacks> sounding(16 * 128); // per channel and key
        bool hasChannelEvents = false;
        // The volume, pan, reverb send and program per channel before its first
        // note; they go to the channel's source, if it gets one.
        std::array<std::vector<MixControl>, 16> beforeOf{};
        std::array<bool, 16> chorusOf{};
        std::array<bool, 16> started{};
        // The sustain pedal per channel: where it went down while it is down.
        std::array<std::optional<std::int64_t>, 16> downOf{};
        std::array<std::vector<Pedalling>, 16> pedalsOf{};
        core::HatPedal hatPedal{}; // controller 4 of the drums' channel, once it is told
        std::array<std::uint8_t, 16> palmOf{};
        const std::size_t firstSource = out.sources.size();
        const auto source = [&](int channel) -> Source& {
            auto& index = sourceOf[static_cast<std::size_t>(channel)];
            if (!index) {
                if (out.sources.size() >= budget.budget().maxTracks + 16) {
                    budget.checkTracks(out.sources.size() + 1);
                }
                index = out.sources.size();
                out.sources.push_back(Source{.channel = channel});
            }
            return out.sources[*index];
        };
        // Where a volume, pan, send or program of `channel` goes now: what it
        // starts with, or its changes once it has sounded.
        const auto controlled = [&](int channel) -> std::vector<MixControl>& {
            const auto c = static_cast<std::size_t>(channel);
            return started[c] ? source(channel).mix : beforeOf[c];
        };
        for (const MidiEvent& event : track.events) {
            if (event.status == detail::kMetaEvent) {
                readMeta(event, out, trackName, instrumentName, lyrics, texts, warnings);
                continue;
            }
            if (!event.isChannelMessage()) {
                continue;
            }
            hasChannelEvents = true;
            const int channel = event.channel();
            const int kind = event.kind();
            const int key = event.data[0];
            auto& queue = sounding[static_cast<std::size_t>(channel * 128 + (key & 0x7F))];
            if (kind == detail::kNoteOn && event.data[1] > 0) {
                (void)source(channel);
                started[static_cast<std::size_t>(channel)] = true;
                trackHasNotes = true;
                anyNotes = true;
                lastTrackNoteTick = std::max(lastTrackNoteTick, event.tick);
                queue.waiting.push_back({.start = event.tick,
                                         .velocity = event.data[1],
                                         .palm = palmOf[static_cast<std::size_t>(channel)]});
                if (channel == detail::kPercussionChannel && hatKey(key)) {
                    queue.waiting.back().pedal = hatPedal;
                }
            } else if (kind == detail::kNoteOff || kind == detail::kNoteOn) {
                if (!queue.waiting.empty()) {
                    budget.addNotes(1);
                    lastTrackNoteTick = std::max(lastTrackNoteTick, event.tick);
                    queue.endOldest(event.tick, key, source(channel).notes, hatPedal);
                }
            } else if (const std::optional<MixControl> control = controlOf(event)) {
                // The last program before the channel's first note is its
                // instrument's; later ones change its sound (ADR-0208).
                if (kind == detail::kProgramChange) {
                    (void)source(channel);
                }
                controlled(channel).push_back(*control);
            } else if (kind == detail::kController && event.data[0] == 93) {
                chorusOf[static_cast<std::size_t>(channel)] =
                    chorusOf[static_cast<std::size_t>(channel)] || event.data[1] > 0;
            } else if (kind == detail::kController && event.data[0] == 4 &&
                       channel == detail::kPercussionChannel) {
                hatPedal = {static_cast<std::int8_t>(event.data[1])};
            } else if (kind == detail::kController && event.data[0] == detail::kPalmController) {
                palmOf[static_cast<std::size_t>(channel)] = event.data[1];
            } else if (kind == detail::kController && event.data[0] == 64) {
                auto& down = downOf[static_cast<std::size_t>(channel)];
                if (event.data[1] >= 64 && !down) {
                    down = event.tick;
                } else if (event.data[1] < 64 && down) {
                    if (event.tick > *down) {
                        pedalsOf[static_cast<std::size_t>(channel)].push_back(
                            {.down = *down, .up = event.tick});
                    }
                    down.reset();
                }
            } else if (kind == detail::kPitchBend && (event.data[0] != 0 || event.data[1] != 64)) {
                warnings.add("", "pitch bends dropped");
            }
        }
        if (file.format != 0 && t == 0 && !hasChannelEvents) {
            conductorEnd = track.end;
        }
        std::int64_t effectiveTrackEnd = 0;
        if (trackHasNotes) {
            // End-of-track can trail legitimate ending rests, never millions of empty bars.
            const std::int64_t maxTrailingTicks = 8 * std::int64_t{file.division};
            const std::int64_t cap =
                lastTrackNoteTick <= std::numeric_limits<std::int64_t>::max() - maxTrailingTicks
                    ? lastTrackNoteTick + maxTrailingTicks
                    : std::numeric_limits<std::int64_t>::max();
            effectiveTrackEnd = std::clamp<std::int64_t>(track.end, 0, cap);
            out.end = std::max(out.end, effectiveTrackEnd);
        } else if (track.end >= 0 && track.end <= 128 * std::int64_t{file.division}) {
            maxSmallEmptyEnd = std::max(maxSmallEmptyEnd, track.end);
        }
        for (std::size_t channel = 0; channel < sourceOf.size(); ++channel) {
            if (sourceOf[channel]) {
                Source& s = out.sources[*sourceOf[channel]];
                s.before = std::move(beforeOf[channel]);
                readInitial(s);
                s.chorus = chorusOf[channel];
                if (downOf[channel] && effectiveTrackEnd > *downOf[channel]) { // down to the end
                    pedalsOf[channel].push_back(
                        {.down = *downOf[channel], .up = effectiveTrackEnd});
                }
                s.pedals = std::move(pedalsOf[channel]);
            }
        }
        // Notes still sounding at the end of the track end there.
        bool unterminated = false;
        for (int channel = 0; channel < 16; ++channel) {
            for (int key = 0; key < 128; ++key) {
                KeyAttacks& queue = sounding[static_cast<std::size_t>(channel * 128 + key)];
                while (!queue.waiting.empty()) {
                    budget.addNotes(1);
                    queue.endOldest(effectiveTrackEnd, key, source(channel).notes, hatPedal);
                    unterminated = true;
                }
            }
        }
        if (unterminated) {
            warnings.add("", "notes without a note-off end with their track");
        }
        for (std::size_t s = firstSource; s < out.sources.size(); ++s) {
            std::ranges::stable_sort(out.sources[s].notes, [](const RawNote& a, const RawNote& b) {
                return std::tie(a.start, a.key) < std::tie(b.start, b.key);
            });
        }
        // A guitar's channels, one a string, become one source (ADR-0257).
        std::vector<Timed<NamedTuning>> tunings;
        std::erase_if(texts, [&tunings](const Timed<std::string>& text) {
            const std::optional<NamedTuning> named = readTuningText(text.value);
            if (named) {
                tunings.push_back({.tick = text.tick, .value = *named});
            }
            return named.has_value();
        });
        std::ranges::stable_sort(tunings, {}, &Timed<NamedTuning>::tick);
        // Before the strings are told apart: their programs say what they are.
        shareSetups(std::span(out.sources).subspan(firstSource), setups);
        readStrings(out.sources, firstSource, tunings, file.division);
        budget.checkTracks(out.sources.size());
        // The first track of a format 1 file without notes is the conductor
        // track: its name is the title. In format 0 too.
        const bool leading = file.format != 0 && t == 0 && !trackHasNotes;
        // A channel without notes is only set up when its track plays others,
        // leads the file or sets up several. Alone, it is an empty track, as
        // Ghostnote writes one.
        if (trackHasNotes || leading || out.sources.size() - firstSource > 1) {
            for (std::size_t s = firstSource; s < out.sources.size(); ++s) {
                out.sources[s].setupOnly = out.sources[s].notes.empty();
            }
        }
        const bool conductor = leading || (file.format == 0 && t == 0);
        if (conductor && out.title.empty()) {
            out.title = trackName;
        }
        for (std::size_t s = firstSource; s < out.sources.size(); ++s) {
            if (file.format != 0) {
                out.sources[s].trackName = trackName;
            }
            out.sources[s].instrumentName = instrumentName;
        }
        if (!lyrics.empty()) {
            out.lyrics.push_back({.events = std::move(lyrics),
                                  .firstSource = firstSource,
                                  .endSource = out.sources.size()});
        }
        if (!texts.empty()) {
            out.texts.push_back({.events = std::move(texts),
                                 .firstSource = firstSource,
                                 .endSource = out.sources.size()});
        }
    }
    // A file of settings alone keeps them as empty tracks.
    if (anyNotes) {
        dropSetups(out);
    }
    placeHats(file, out.sources);
    readKaraoke(out);
    if (!anyNotes) {
        out.end = maxSmallEmptyEnd;
    }
    for (const Source& source : out.sources) {
        for (const RawNote& note : source.notes) {
            out.end = std::max(out.end, note.end);
            out.lastStart = std::max(out.lastStart, note.start);
        }
    }
    // The conductor track ends with the song, its empty measures too
    // (ADR-0009), up to a length no song leaves empty.
    if (anyNotes && conductorEnd > out.end) {
        const std::int64_t most = out.end + (kMostEmptyQuarters * std::int64_t{file.division});
        if (conductorEnd > most) {
            warnings.add("", "empty measures long after the last note dropped");
        } else {
            out.end = conductorEnd;
        }
    }
    const auto byTick = [](const auto& a, const auto& b) {
        return a.tick < b.tick;
    };
    std::ranges::stable_sort(out.times, byTick);
    std::ranges::stable_sort(out.keys, byTick);
    std::ranges::stable_sort(out.tempos, byTick);
    std::ranges::stable_sort(out.markers, byTick);
    return out;
}

// ---- Lyrics (ADR-0084) ------------------------------------------------------------

/// The syllables of a track's Lyric events, one per event: spaces, line ends
/// and karaoke's "/" and "\" around it are not part of it, and a hyphen after
/// it, or before the next, joins it to the next. Many files end each word with
/// a space (or start the next with one, or with a new line) and leave the
/// syllables of a word bare: when most syllables that a hyphen does not join
/// are parted so, one that is not joins the next. A line break after a syllable
/// or before the next, or a karaoke mark before it, ends its line (ADR-0480).
/// Events left empty sing nothing.
std::vector<Timed<Syllable>> syllablesOf(const std::vector<Timed<std::string>>& events) {
    static constexpr std::string_view kMarks = " \t\r\n/\\";
    const auto trim = [](std::string_view text) {
        const auto first = text.find_first_not_of(kMarks);
        if (first == std::string_view::npos) {
            return std::string_view{};
        }
        return text.substr(first, text.find_last_not_of(kMarks) - first + 1);
    };
    const auto parted = [&](std::size_t i) {
        const std::string& text = events[i].value;
        if (!text.empty() && kMarks.find(text.back()) != std::string_view::npos) {
            return true;
        }
        if (i + 1 < events.size()) {
            const std::string& next = events[i + 1].value;
            return next.empty() || kMarks.find(next.front()) != std::string_view::npos;
        }
        return true;
    };
    // Whether the event starts a line, and ends one.
    const auto starts = [](std::string_view text) {
        const auto word = std::min(text.find_first_not_of(kMarks), text.size());
        return text.substr(0, word).find_first_of("\r\n/\\") != std::string_view::npos;
    };
    const auto ends = [](std::string_view text) {
        const auto word = text.find_last_not_of(kMarks);
        return word != std::string_view::npos &&
               text.substr(word).find_first_of("\r\n") != std::string_view::npos;
    };
    std::vector<Timed<Syllable>> out;
    std::vector<bool> spaced; // whether the syllable is parted from the next
    for (std::size_t i = 0; i < events.size(); ++i) {
        const auto& [tick, text] = events[i];
        std::string_view word = trim(text);
        if (!out.empty() && starts(text)) {
            out.back().value.lineEnd = true;
        }
        if (!word.empty() && word.front() == '-') {
            if (!out.empty()) {
                out.back().value.hyphen = true;
            }
            const auto rest = word.find_first_not_of('-');
            word = rest == std::string_view::npos ? std::string_view{} : trim(word.substr(rest));
        }
        bool hyphen = false;
        while (!word.empty() && word.back() == '-') {
            word.remove_suffix(1);
            hyphen = true;
        }
        word = trim(word);
        if (!word.empty()) {
            out.push_back(
                {tick,
                 Syllable{.text = std::string(word), .hyphen = hyphen, .lineEnd = ends(text)}});
            spaced.push_back(parted(i));
        } else if (hyphen && !out.empty()) {
            out.back().value.hyphen = true;
        }
    }
    if (out.size() < 2) {
        return out;
    }
    std::size_t bare = 0;   // syllables before the last that no hyphen joins
    std::size_t spaces = 0; // and of those, the ones parted from the next
    for (std::size_t i = 0; i + 1 < out.size(); ++i) {
        if (!out[i].value.hyphen) {
            ++bare;
            if (spaced[i]) {
                ++spaces;
            }
        }
    }
    if (spaces > 0 && spaces * 3 >= bare) {
        for (std::size_t i = 0; i + 1 < out.size(); ++i) {
            out[i].value.hyphen = out[i].value.hyphen || !spaced[i];
        }
    }
    return out;
}

/// The note of `notes` (sorted by start) that starts nearest `tick`, at most
/// `reach` ticks away; the highest of a chord, where the melody usually is.
const RawNote* noteAt(const std::vector<RawNote>& notes, std::int64_t tick, std::int64_t reach) {
    const RawNote* best = nullptr;
    auto it = std::ranges::lower_bound(notes, tick - reach, {}, &RawNote::start);
    for (; it != notes.end() && it->start <= tick + reach; ++it) {
        if (best == nullptr || std::abs(it->start - tick) <= std::abs(best->start - tick)) {
            best = &*it;
        }
    }
    return best;
}

/// Gives each track's Lyric events to the source whose notes start with most
/// of them, the higher notes when two match as many (the melody over its
/// accompaniment): one of the same MIDI track when any matches, else any of
/// the file (a track of words only). Drums sing nothing.
void assignLyrics(Gathered& out, int division, Warnings& warnings) {
    const std::int64_t reach = std::max(1, division / 8); // a 32nd note
    std::vector<detail::KeyIndex> lyricIndex(out.sources.size());
    for (const LyricLine& line : out.lyrics) {
        const std::vector<Timed<Syllable>> syllables = syllablesOf(line.events);
        if (syllables.empty()) {
            continue;
        }
        // How many syllables the source's notes start with, and their keys added up.
        const auto matches = [&](const Source& source) {
            std::pair<std::size_t, long long> found{};
            if (source.channel == detail::kPercussionChannel) {
                return found;
            }
            for (const Timed<Syllable>& syllable : syllables) {
                if (const RawNote* note = noteAt(source.notes, syllable.tick, reach)) {
                    ++found.first;
                    found.second += note->key;
                }
            }
            return found;
        };
        const auto bestOf = [&](std::size_t first, std::size_t end) {
            std::optional<std::size_t> best;
            std::pair<std::size_t, long long> most{};
            for (std::size_t s = first; s < end; ++s) {
                if (const auto found = matches(out.sources[s]); found.first > 0 && found > most) {
                    best = s;
                    most = found;
                }
            }
            return best;
        };
        std::optional<std::size_t> target = bestOf(line.firstSource, line.endSource);
        if (!target) {
            target = bestOf(0, out.sources.size());
        }
        if (!target) {
            warnings.add("", "lyrics off the notes dropped");
            continue;
        }
        Source& source = out.sources[*target];
        detail::KeyIndex& starts = lyricIndex[*target];
        for (const auto& [tick, syllable] : syllables) {
            const RawNote* note = noteAt(source.notes, tick, reach);
            if (note == nullptr) {
                warnings.add("", "lyrics off the notes dropped");
                continue;
            }
            const std::size_t taken = starts.find(
                source.lyrics.size(),
                [&] { return detail::mixHash(static_cast<std::size_t>(note->start)); },
                [&](std::size_t i) { return source.lyrics[i].start == note->start; });
            if (taken != detail::KeyIndex::kNotFound) {
                warnings.add("", "lyrics sharing a note dropped");
                continue;
            }
            source.lyrics.push_back({.start = note->start, .key = note->key, .syllable = syllable});
            starts.record(source.lyrics.size(), [&](std::size_t i) {
                return detail::mixHash(static_cast<std::size_t>(source.lyrics[i].start));
            });
        }
    }
    for (Source& source : out.sources) {
        std::ranges::stable_sort(source.lyrics, {}, &SungSyllable::start);
    }
}

// ---- Measures ---------------------------------------------------------------

bool isCompound(const TimeSignature& time) {
    return time.numerator() % 3 == 0 && time.numerator() > 3 && time.denominator() >= 8;
}

struct MeasureInfo {
    Fraction start{};
    TimeSignature time{};
    KeySignature key{};
    std::string section{};     // the first marker in it (ADR-0062)
    std::size_t firstCell = 0; // index of its first grid cell in the song

    [[nodiscard]] Fraction length() const { return time.measureLength(); }
    [[nodiscard]] Fraction end() const { return start + length(); }
    /// What the beat is for writing rhythms: the dotted beat in compound meters.
    [[nodiscard]] Fraction beat() const {
        return isCompound(time) ? Fraction(3, time.denominator()) : time.beatLength();
    }
    /// The span a rhythm grid is chosen for: the beat, but at most a quarter note.
    [[nodiscard]] Fraction cell() const {
        if (isCompound(time)) {
            return Fraction(3, time.denominator());
        }
        return time.denominator() <= 4 ? Fraction(1, 4) : time.beatLength();
    }
    [[nodiscard]] std::size_t cellCount() const {
        return static_cast<std::size_t>((length() / cell()).numerator());
    }
};

// A meter that lasts `length` (a measure cut short by a meter change), or nullopt.
std::optional<TimeSignature> meterFor(const Fraction& length, int denominator) {
    const std::int64_t den = std::max<std::int64_t>(denominator, length.denominator());
    const Fraction count = length * Fraction(den);
    if (count.denominator() != 1 || count.numerator() < 1 ||
        count.numerator() > TimeSignature::kMaxNumerator || den > 64 || (den & (den - 1)) != 0) {
        return std::nullopt;
    }
    return TimeSignature(static_cast<int>(count.numerator()), static_cast<int>(den));
}

std::vector<MeasureInfo> layMeasures(const Gathered& in, int division, Warnings& warnings,
                                     const detail::ImportBudget& budget) {
    const auto at = [division](std::int64_t tick) {
        return Fraction(tick, 4 * std::int64_t{division});
    };
    const Fraction songEnd = at(in.end);
    std::vector<MeasureInfo> measures;
    TimeSignature time;
    std::size_t nextTime = 0;
    const auto applyTimesUpTo = [&](const Fraction& position) {
        while (nextTime < in.times.size() && at(in.times[nextTime].tick) <= position) {
            time = in.times[nextTime++].value;
        }
    };
    Fraction position;
    applyTimesUpTo(position);
    while (position < songEnd) {
        detail::checkLimit("MIDI", "measures", measures.size() + 1, budget.maxMeasures);
        Fraction length = time.measureLength();
        TimeSignature meter = time;
        if (nextTime < in.times.size()) {
            const Fraction change = at(in.times[nextTime].tick);
            if (change < position + length) {
                if (const auto cut = meterFor(change - position, time.denominator())) {
                    meter = *cut;
                    length = change - position;
                } else {
                    // Applied where this measure ends.
                    warnings.add("", "meter changes inside a measure moved to the next measure",
                                 measures.size());
                }
            }
        }
        measures.push_back(MeasureInfo{.start = position, .time = meter});
        position += length;
        applyTimesUpTo(position);
    }
    // Played music often releases its last notes, and ends its tracks, just after
    // the last barline: a final measure that would hold only that (less than a
    // sixteenth note, no note starting in it) is not kept. An end exactly on a
    // barline, as written files have, always is.
    if (measures.size() > 1) {
        const MeasureInfo& last = measures.back();
        if (songEnd - last.start < Fraction(1, 16) && songEnd < last.end() &&
            at(in.lastStart) < last.start) {
            measures.pop_back();
        }
    }

    // Keys at measure starts; tempo changes inside measures.
    std::size_t cells = 0;
    std::size_t nextKey = 0;
    KeySignature key;
    for (std::size_t m = 0; m < measures.size(); ++m) {
        MeasureInfo& measure = measures[m];
        while (nextKey < in.keys.size() && at(in.keys[nextKey].tick) <= measure.start) {
            if (at(in.keys[nextKey].tick) < measure.start) {
                warnings.add("", "key changes inside a measure moved to the next measure", m - 1);
            }
            key = in.keys[nextKey++].value;
        }
        measure.key = key;
        measure.firstCell = cells;
        cells += measure.cellCount();
    }
    // A marker names the section of the measure it falls in; the first wins.
    for (const auto& marker : in.markers) {
        const Fraction when = at(marker.tick);
        const std::string_view text = marker.value;
        const auto first = text.find_first_not_of(" \t\r\n");
        std::string name(first == std::string_view::npos
                             ? std::string_view{}
                             : text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1));
        if (name.empty() || measures.empty() || when >= measures.back().end()) {
            continue;
        }
        const auto after = std::ranges::upper_bound(measures, when, {}, &MeasureInfo::start);
        MeasureInfo& measure = *std::prev(after);
        if (measure.section.empty()) {
            measure.section = std::move(name);
        }
    }
    return measures;
}

// ---- Rhythm grids -------------------------------------------------------------

// A plain written duration (no tuplet, up to two dots) and its length.
struct Plain {
    Duration duration{};
    Fraction length{};
};

// Every plain duration, longest first (lengths computed once: normalising
// fractions is most of the cost of writing rhythms).
const std::vector<Plain>& plainDurations() {
    static const std::vector<Plain> durations = [] {
        std::vector<Plain> all;
        for (int value = 0; value <= static_cast<int>(NoteValue::HundredTwentyEighth); ++value) {
            for (int dots = 0; dots <= 2; ++dots) {
                if (value + dots <= static_cast<int>(NoteValue::HundredTwentyEighth)) {
                    const Duration duration(static_cast<NoteValue>(value), dots);
                    all.push_back(Plain{.duration = duration, .length = duration.length()});
                }
            }
        }
        std::ranges::stable_sort(
            all, [](const Plain& a, const Plain& b) { return a.length > b.length; });
        return all;
    }();
    return durations;
}

bool isPlainLength(const Fraction& length) {
    return std::ranges::any_of(plainDurations(),
                               [&length](const Plain& plain) { return plain.length == length; });
}

// How a grid of `subdivisions` per cell is written: plain values, or a tuplet
// whose written unit is the next longer power-of-two value.
struct GridSpelling {
    Fraction unit{};    // sounding length of one grid step
    Fraction written{}; // written length of one grid step
    Tuplet tuplet{};    // none for plain grids
};

std::optional<GridSpelling> computeGridSpelling(const Fraction& cell, int subdivisions) {
    const Fraction unit = cell / Fraction(subdivisions);
    if (isPlainLength(unit)) {
        return GridSpelling{.unit = unit, .written = unit};
    }
    for (int value = static_cast<int>(NoteValue::HundredTwentyEighth); value >= 0; --value) {
        const Fraction written = core::noteValueLength(static_cast<NoteValue>(value));
        if (written >= unit) {
            const Fraction ratio = unit / written; // normal / actual
            if (ratio.numerator() > Tuplet::kMaxCount || ratio.denominator() > Tuplet::kMaxCount) {
                return std::nullopt;
            }
            return GridSpelling{.unit = unit,
                                .written = written,
                                .tuplet = Tuplet(static_cast<int>(ratio.denominator()),
                                                 static_cast<int>(ratio.numerator()))};
        }
    }
    return std::nullopt;
}

// Memoized per thread: a song has few cell lengths and grids.
const std::optional<GridSpelling>& gridSpelling(const Fraction& cell, int subdivisions) {
    thread_local std::map<std::tuple<std::int64_t, std::int64_t, int>, std::optional<GridSpelling>>
        cache;
    const auto [entry, added] =
        cache.try_emplace({cell.numerator(), cell.denominator(), subdivisions});
    if (added) {
        entry->second = computeGridSpelling(cell, subdivisions);
    }
    return entry->second;
}

struct Candidate {
    int subdivisions;
    double weight; // performance fitting: higher costs more
};

// Grids tried for exact (quantized) music, simplest first.
constexpr std::array<Candidate, 15> kSimpleExact{{{1, 1},
                                                  {2, 1},
                                                  {4, 1},
                                                  {3, 1},
                                                  {8, 1},
                                                  {6, 1},
                                                  {16, 1},
                                                  {12, 1},
                                                  {5, 1},
                                                  {10, 1},
                                                  {7, 1},
                                                  {14, 1},
                                                  {32, 1},
                                                  {24, 1},
                                                  {9, 1}}};
constexpr std::array<Candidate, 11> kCompoundExact{
    {{1, 1}, {3, 1}, {6, 1}, {2, 1}, {12, 1}, {4, 1}, {24, 1}, {8, 1}, {5, 1}, {9, 1}, {7, 1}}};
// Grids for played music: sixteenths and triplets, finer grids only when they
// fit much better.
// Note ends do not count: releases are loose in played music.
constexpr std::array<Candidate, 6> kSimplePlayed{
    {{1, 0.6}, {2, 0.8}, {4, 1.0}, {3, 1.0}, {8, 1.6}, {6, 1.6}}};
constexpr std::array<Candidate, 6> kCompoundPlayed{
    {{1, 0.6}, {3, 0.8}, {6, 1.0}, {2, 1.0}, {12, 1.6}, {4, 1.3}}};

struct Point {
    double tick = 0;     // where it is
    double weight = 1.0; // 0 for note ends: releases do not choose grids for played music
};

// Grid choice for one track: one subdivision per cell of the song.
class Grids {
public:
    Grids(const std::vector<MeasureInfo>& measures, int division)
        : measures_(measures), ticksPerWhole_(4.0 * division) {
        const std::size_t cells =
            measures.empty() ? 0 : measures.back().firstCell + measures.back().cellCount();
        subdivisions_.assign(cells, 1);
        points_.resize(cells);
    }

    void addPoint(std::int64_t tick, double weight) {
        const auto [cell, offset] = locate(static_cast<double>(tick));
        if (cell >= points_.size() || offset <= 0.0) {
            return; // on a cell boundary: every grid holds it
        }
        points_[cell].push_back(Point{.tick = static_cast<double>(tick), .weight = weight});
    }

    // Picks every cell's grid (see the header comment of importMidi): one that
    // holds its starts and ends or, in a file whose notes end a little early,
    // its starts alone; else the one that fits played music best.
    void choose() {
        if (!chooseExact(false) && !chooseExact(true)) {
            for (std::size_t c = 0; c < points_.size(); ++c) {
                subdivisions_[c] = points_[c].empty() ? 1 : bestFor(c);
            }
        }
    }

    // The grid point nearest to `tick`.
    [[nodiscard]] Fraction snap(std::int64_t tick, bool attack = false) const {
        const auto [cell, offset] = locate(static_cast<double>(tick));
        if (cell >= subdivisions_.size()) {
            return Fraction(tick, static_cast<std::int64_t>(ticksPerWhole_));
        }
        const MeasureInfo& measure = measureOf(cell);
        const Fraction cellStart =
            measure.start +
            measure.cell() * Fraction(static_cast<std::int64_t>(cell - measure.firstCell));
        const int s = subdivisions_[cell];
        const double unitTicks = measure.cell().toDouble() * ticksPerWhole_ / s;
        std::int64_t k = std::isfinite(offset) && std::isfinite(unitTicks) && unitTicks > 0.0
                             ? static_cast<std::int64_t>(std::llround(
                                   std::clamp(offset / unitTicks, 0.0, static_cast<double>(s))))
                             : 0;
        // An attack that rounds up to the final barline still needs a beat.
        // Keep it on the last grid point and preserve its raw onset in NoteTiming.
        if (attack && k == s && cell + 1 == subdivisions_.size()) {
            --k;
        }
        return cellStart + measure.cell() * Fraction(k, s);
    }

    [[nodiscard]] Fraction snapAttack(std::int64_t tick) const { return snap(tick, true); }

    // One grid step of the cell at `position`.
    [[nodiscard]] Fraction unitAt(const Fraction& position) const {
        const std::size_t cell = cellAt(position);
        if (cell >= subdivisions_.size()) {
            return Fraction(1, 16);
        }
        return measureOf(cell).cell() / Fraction(subdivisions_[cell]);
    }

    [[nodiscard]] int subdivisionsOf(std::size_t cell) const { return subdivisions_[cell]; }

private:
    // Gives every cell its exact grid when at least 90 % of the cells with
    // points have one, and the others the best one. Of the starts alone when
    // `startsOnly`: a cell with only ends then has no say.
    bool chooseExact(bool startsOnly) {
        std::size_t withPoints = 0;
        std::size_t exact = 0;
        std::vector<std::optional<int>> grids(points_.size());
        for (std::size_t c = 0; c < points_.size(); ++c) {
            if (std::ranges::all_of(points_[c], [startsOnly](const Point& point) {
                    return startsOnly && point.weight <= 0.0;
                })) {
                continue;
            }
            ++withPoints;
            grids[c] = exactFor(c, startsOnly);
            if (grids[c]) {
                ++exact;
            }
        }
        if (exact * 10 < withPoints * 9) {
            return false;
        }
        for (std::size_t c = 0; c < points_.size(); ++c) {
            if (!points_[c].empty()) {
                subdivisions_[c] = grids[c] ? *grids[c] : bestFor(c);
            }
        }
        return true;
    }

    [[nodiscard]] const MeasureInfo& measureOf(std::size_t cell) const {
        const auto after = std::ranges::upper_bound(measures_, cell, {}, &MeasureInfo::firstCell);
        return *std::prev(after);
    }

    [[nodiscard]] std::size_t cellAt(const Fraction& position) const {
        const auto after = std::ranges::upper_bound(measures_, position, {}, &MeasureInfo::start);
        if (after == measures_.begin()) {
            return 0;
        }
        const MeasureInfo& measure = *std::prev(after);
        const Fraction offset = (position - measure.start) / measure.cell();
        return measure.firstCell +
               static_cast<std::size_t>(offset.numerator() / offset.denominator());
    }

    // Cell index and ticks from the cell's start.
    [[nodiscard]] std::pair<std::size_t, double> locate(double tick) const {
        const double whole = tick / ticksPerWhole_;
        auto after = std::ranges::upper_bound(
            measures_, whole, {}, [](const MeasureInfo& m) { return m.start.toDouble(); });
        if (after == measures_.begin() || whole >= measures_.back().end().toDouble()) {
            return {points_.size(), 0.0}; // outside the song (its end is on the grid)
        }
        const MeasureInfo& measure = *std::prev(after);
        const double cellTicks = measure.cell().toDouble() * ticksPerWhole_;
        const double fromStart = tick - measure.start.toDouble() * ticksPerWhole_;
        auto index = static_cast<std::size_t>(std::floor(fromStart / cellTicks + 1e-9));
        index = std::min(index, measure.cellCount() == 0 ? 0 : measure.cellCount() - 1);
        const double offset = fromStart - static_cast<double>(index) * cellTicks;
        return {measure.firstCell + index, offset < 1e-6 ? 0.0 : offset};
    }

    [[nodiscard]] bool usable(const MeasureInfo& measure, int subdivisions) const {
        const Fraction cell = measure.cell();
        const auto& spelling = gridSpelling(cell, subdivisions);
        const double unitTicks = cell.toDouble() * ticksPerWhole_ / subdivisions;
        return spelling && spelling->written >= Fraction(1, 128) && unitTicks >= 2.0;
    }

    // Largest distance from a point to the grid, of the starts alone when
    // `startsOnly`, and the weighted sum.
    [[nodiscard]] std::pair<double, double> error(std::size_t cell, int subdivisions,
                                                  bool startsOnly = false) const {
        const MeasureInfo& measure = measureOf(cell);
        const double cellStart =
            (measure.start +
             measure.cell() * Fraction(static_cast<std::int64_t>(cell - measure.firstCell)))
                .toDouble() *
            ticksPerWhole_;
        const double unitTicks = measure.cell().toDouble() * ticksPerWhole_ / subdivisions;
        double largest = 0;
        double sum = 0;
        for (const Point& point : points_[cell]) {
            const double steps = (point.tick - cellStart) / unitTicks;
            const double distance = std::abs(steps - std::round(steps)) * unitTicks;
            if (!startsOnly || point.weight > 0.0) {
                largest = std::max(largest, distance);
            }
            sum += distance * point.weight;
        }
        return {largest, sum};
    }

    [[nodiscard]] static std::span<const Candidate> playedGrids(const MeasureInfo& measure) {
        return isCompound(measure.time) ? std::span<const Candidate>(kCompoundPlayed)
                                        : std::span<const Candidate>(kSimplePlayed);
    }

    // Whether the starts of a cell say that it was written on a grid played
    // music is not tried on: a swung or late start is near a step of a fine
    // grid by chance, but only a run of notes fills half its steps, the beat's
    // own counted.
    [[nodiscard]] bool fills(std::size_t cell, int subdivisions) const {
        const double unitTicks = measureOf(cell).cell().toDouble() * ticksPerWhole_ / subdivisions;
        std::bitset<64> steps(1);
        for (const Point& point : points_[cell]) {
            if (point.weight > 0.0) {
                const auto step = std::llround(locate(point.tick).second / unitTicks);
                steps.set(static_cast<std::size_t>(step % subdivisions));
            }
        }
        return steps.count() * 2 >= static_cast<std::size_t>(subdivisions);
    }

    [[nodiscard]] std::optional<int> exactFor(std::size_t cell, bool startsOnly) const {
        const MeasureInfo& measure = measureOf(cell);
        const auto exactList = [&]() -> std::span<const Candidate> {
            return isCompound(measure.time) ? std::span<const Candidate>(kCompoundExact)
                                            : std::span<const Candidate>(kSimpleExact);
        }();
        for (const Candidate& candidate : exactList) {
            if (usable(measure, candidate.subdivisions) &&
                error(cell, candidate.subdivisions, startsOnly).first <= 1.0 &&
                (!startsOnly ||
                 std::ranges::contains(playedGrids(measure), candidate.subdivisions,
                                       &Candidate::subdivisions) ||
                 fills(cell, candidate.subdivisions))) {
                return candidate.subdivisions;
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] int bestFor(std::size_t cell) const {
        const MeasureInfo& measure = measureOf(cell);
        int best = 1;
        double bestScore = 0;
        bool first = true;
        for (const Candidate& candidate : playedGrids(measure)) {
            if (!usable(measure, candidate.subdivisions)) {
                continue;
            }
            const double score = error(cell, candidate.subdivisions).second * candidate.weight;
            if (first || score < bestScore - 1e-9) {
                best = candidate.subdivisions;
                bestScore = score;
                first = false;
            }
        }
        return best;
    }

    const std::vector<MeasureInfo>& measures_;
    double ticksPerWhole_;
    std::vector<int> subdivisions_;
    std::vector<std::vector<Point>> points_;
};

// ---- Writing rhythms ----------------------------------------------------------

bool isMultiple(const Fraction& value, const Fraction& unit) {
    return (value / unit).denominator() == 1;
}

Fraction floorTo(const Fraction& value, const Fraction& unit) {
    const Fraction count = value / unit;
    const std::int64_t whole =
        count.numerator() >= 0
            ? count.numerator() / count.denominator()
            : -((-count.numerator() + count.denominator() - 1) / count.denominator());
    return unit * Fraction(whole);
}

// The longest plain duration of at most `length` whose start `at` is a multiple
// of its length when `aligned` (rests). nullptr when none fits.
const Plain* longestPlain(const Fraction& length, const Fraction& at, bool aligned) {
    for (const Plain& plain : plainDurations()) {
        if (plain.length <= length && (!aligned || isMultiple(at, plain.length))) {
            return &plain;
        }
    }
    return nullptr;
}

// The simplest grid of each cell that holds a voice's note and rest boundaries
// (offsets from the measure start): what that voice's rhythm is written on, so
// a triplet in one voice does not turn the other voices into tuplets.
std::vector<int> voiceSubdivisions(const MeasureInfo& measure, const std::vector<Fraction>& points,
                                   const Grids& staffGrids) {
    const Fraction cell = measure.cell();
    const std::size_t count = measure.cellCount();
    // A point on the barline or beyond is in no cell: when all are, nothing
    // is inside and every cell keeps its whole grid.
    const Fraction length = cell * Fraction(static_cast<std::int64_t>(count));
    if (std::ranges::all_of(points, [&](const Fraction& point) {
            return point == Fraction(0) || point >= length;
        })) {
        return std::vector<int>(count, 1);
    }
    std::vector<std::vector<Fraction>> inside(count);
    for (const Fraction& point : points) {
        const Fraction steps = point / cell;
        const auto index = static_cast<std::size_t>(steps.numerator() / steps.denominator());
        const Fraction offset = point - cell * Fraction(static_cast<std::int64_t>(index));
        if (index < count && offset != Fraction(0)) {
            inside[index].push_back(offset);
        }
    }
    const auto candidates = isCompound(measure.time) ? std::span<const Candidate>(kCompoundExact)
                                                     : std::span<const Candidate>(kSimpleExact);
    std::vector<int> result(count, 1);
    for (std::size_t c = 0; c < count; ++c) {
        if (inside[c].empty()) {
            continue;
        }
        result[c] = staffGrids.subdivisionsOf(measure.firstCell + c); // holds every point
        for (const Candidate& candidate : candidates) {
            const auto& spelling = gridSpelling(cell, candidate.subdivisions);
            if (spelling && spelling->written >= Fraction(1, 128) &&
                std::ranges::all_of(inside[c], [&](const Fraction& offset) {
                    return isMultiple(offset, spelling->unit);
                })) {
                result[c] = candidate.subdivisions;
                break;
            }
        }
    }
    return result;
}

// Writes [from, to) of one measure (offsets from its start) as durations:
// tuplet cells are written by themselves; a note that starts off the beat is
// cut at the next beat; otherwise the longest value that fits is taken (rests
// also aligned to their own length).
std::vector<Duration> spellRhythm(const MeasureInfo& measure, std::span<const int> subdivisions,
                                  Fraction from, const Fraction& to, bool rest) {
    std::vector<Duration> out;
    const Fraction cell = measure.cell();
    const Fraction beat = measure.beat();
    const auto spellingOf = [&](std::size_t index) -> const std::optional<GridSpelling>& {
        return gridSpelling(cell, subdivisions[index]);
    };
    while (from < to) {
        const auto index =
            static_cast<std::size_t>((from / cell).numerator() / (from / cell).denominator());
        const Fraction cellStart = cell * Fraction(static_cast<std::int64_t>(index));
        const Fraction cellEnd = cellStart + cell;
        const auto& spelling = spellingOf(index);
        if (spelling && !spelling->tuplet.isNone()) {
            // Inside a tuplet cell: written units, each scaled by the tuplet.
            const Fraction end = std::min(to, cellEnd);
            Fraction written = (end - from) / spelling->unit * spelling->written;
            Fraction at = (from - cellStart) / spelling->unit * spelling->written;
            while (written > Fraction(0)) {
                const Plain* d = longestPlain(written, at, rest);
                if (d == nullptr) {
                    d = longestPlain(written, at, false);
                }
                if (d == nullptr) {
                    break; // finer than a 128th: cannot happen on the grids used
                }
                out.emplace_back(d->duration.value(), d->duration.dots(), spelling->tuplet);
                written -= d->length;
                at += d->length;
            }
            from = end;
            continue;
        }
        // Straight: stop at the next tuplet cell, and at the next beat when off the beat.
        Fraction limit = to;
        for (std::size_t next = index + 1; cell * Fraction(static_cast<std::int64_t>(next)) < limit;
             ++next) {
            if (const auto s = spellingOf(next); s && !s->tuplet.isNone()) {
                limit = cell * Fraction(static_cast<std::int64_t>(next));
                break;
            }
        }
        if (!isMultiple(from, beat)) {
            limit = std::min(limit, floorTo(from, beat) + beat);
        }
        const Plain* d = longestPlain(limit - from, from, rest);
        if (d == nullptr) {
            d = longestPlain(limit - from, from, false);
        }
        if (d == nullptr) {
            break; // finer than a 128th: cannot happen on the grids used
        }
        out.push_back(d->duration);
        from += d->length;
    }
    return out;
}

// ---- Voices -------------------------------------------------------------------

struct PlacedNote {
    Fraction start{};
    Fraction end{};
    int key = 0;
    std::int16_t velocity = 0;
    std::int8_t string = 0; // 0 for none
    core::HatPedal pedal{};
    std::uint8_t palm = 0; // controller 21
    std::int64_t rawStart = 0;
    std::int64_t rawEnd = 0;
};

// A note of a chord: its key, how hard it is struck, its string (0 for none),
// and the raw MIDI start and end ticks from which played timing is derived.
struct Struck {
    int key = 0;
    std::int16_t velocity = 0;
    std::int8_t string = 0;
    core::HatPedal pedal{};
    std::uint8_t palm = 0; // controller 21
    std::int64_t rawStart = 0;
    std::int64_t rawEnd = 0;
};

struct Chord {
    Fraction start{};
    Fraction end{};
    std::vector<Struck> notes{}; // highest first
};

using Voices = std::array<std::vector<Chord>, core::Measure::kMaxVoices>;

// Notes that start and end together form chords; each chord goes to the first
// voice that is free when it starts (higher chords first). With all voices busy,
// the voice that frees first is cut short.
Voices assignVoices(std::vector<PlacedNote> notes, bool& shortened) {
    std::ranges::stable_sort(notes, [](const PlacedNote& a, const PlacedNote& b) {
        return std::tie(a.start, b.key) < std::tie(b.start, a.key);
    });
    std::vector<Chord> chords;
    for (const PlacedNote& note : notes) {
        // Chords starting with this note are at the back.
        bool joined = false;
        for (auto c = chords.rbegin(); c != chords.rend() && c->start == note.start; ++c) {
            if (c->end == note.end) {
                c->notes.push_back({.key = note.key,
                                    .velocity = note.velocity,
                                    .string = note.string,
                                    .pedal = note.pedal,
                                    .palm = note.palm,
                                    .rawStart = note.rawStart,
                                    .rawEnd = note.rawEnd});
                joined = true;
                break;
            }
        }
        if (!joined) {
            chords.push_back(Chord{.start = note.start,
                                   .end = note.end,
                                   .notes = {{.key = note.key,
                                              .velocity = note.velocity,
                                              .string = note.string,
                                              .pedal = note.pedal,
                                              .palm = note.palm,
                                              .rawStart = note.rawStart,
                                              .rawEnd = note.rawEnd}}});
        }
    }
    Voices voices;
    for (Chord& chord : chords) {
        std::size_t target = voices.size();
        for (std::size_t v = 0; v < voices.size(); ++v) {
            if (voices[v].empty() || voices[v].back().end <= chord.start) {
                target = v;
                break;
            }
        }
        if (target == voices.size()) {
            target = 0;
            for (std::size_t v = 1; v < voices.size(); ++v) {
                if (voices[v].back().end < voices[target].back().end) {
                    target = v;
                }
            }
            Chord& last = voices[target].back();
            shortened = true;
            if (last.start < chord.start) {
                last.end = chord.start;
            } else { // same start: join the chord with its length
                for (const auto& note : chord.notes) {
                    last.notes.push_back(note);
                }
                continue;
            }
        }
        voices[target].push_back(std::move(chord));
    }
    return voices;
}

core::Dynamic dynamicFor(int velocity) {
    core::Dynamic best = core::Dynamic::MF;
    int bestDistance = 1000;
    for (int d = 0; d <= static_cast<int>(core::Dynamic::FFF); ++d) {
        const auto dynamic = static_cast<core::Dynamic>(d);
        const int distance = std::abs(core::dynamicVelocity(dynamic) - velocity);
        if (distance < bestDistance) {
            best = dynamic;
            bestDistance = distance;
        }
    }
    return best;
}

// ---- Loudness (ADR-0045) ----------------------------------------------------------

constexpr int kOnDynamic = 2;    // a velocity this close to a dynamic's was written from it
constexpr int kHoldDynamic = 12; // a measure keeps the dynamic before within this of it
constexpr int kAccentFrom = 20;  // above the measure's dynamic: an accent from here...
constexpr int kMarcatoFrom = 36; // ...a marcato from here
constexpr int kGhostFrom = 28;   // below it: a ghost note from here

// A note struck at `start` with `velocity`.
struct Strike {
    Fraction start{};
    int velocity = 0;
};

// How a staff's velocities are written.
struct StaffLoudness {
    bool written = true; // every velocity on a dynamic's: each note its nearest dynamic
    std::vector<std::optional<core::Dynamic>> measures{}; // played: the dynamic of each measure
};

struct Loudness {
    core::Dynamic dynamic = core::Dynamic::MF;
    core::Accent accent = core::Accent::None;
    bool ghost = false;
};

// The measure that `at` falls in.
std::size_t measureAt(const std::vector<MeasureInfo>& measures, const Fraction& at) {
    const auto after = std::ranges::upper_bound(measures, at, {}, &MeasureInfo::start);
    return after == measures.begin() ? 0 : static_cast<std::size_t>(after - measures.begin()) - 1;
}

// Velocities all within kOnDynamic of a dynamic's were written from dynamics
// (by Ghostnote or another notation program) and stay one per note. Others were
// played: each measure takes the dynamic nearest its median velocity, or keeps
// the dynamic before when that is within kHoldDynamic of the median.
StaffLoudness staffLoudness(const std::vector<Strike>& strikes,
                            const std::vector<MeasureInfo>& measures) {
    StaffLoudness result;
    result.written = std::ranges::all_of(strikes, [](const Strike& strike) {
        return std::abs(core::dynamicVelocity(dynamicFor(strike.velocity)) - strike.velocity) <=
               kOnDynamic;
    });
    if (result.written) {
        return result;
    }
    std::vector<std::vector<int>> velocities(measures.size());
    for (const Strike& strike : strikes) {
        velocities[measureAt(measures, strike.start)].push_back(strike.velocity);
    }
    result.measures.resize(measures.size());
    std::optional<core::Dynamic> previous;
    for (std::size_t m = 0; m < measures.size(); ++m) {
        std::vector<int>& heard = velocities[m];
        if (heard.empty()) {
            continue;
        }
        std::ranges::sort(heard);
        const std::size_t middle = heard.size() / 2;
        const double median = heard.size() % 2 == 1
                                  ? static_cast<double>(heard[middle])
                                  : static_cast<double>(heard[middle - 1] + heard[middle]) / 2.0;
        core::Dynamic dynamic = dynamicFor(static_cast<int>(std::lround(median)));
        if (previous && std::abs(median - static_cast<double>(core::dynamicVelocity(*previous))) <=
                            static_cast<double>(kHoldDynamic)) {
            dynamic = *previous;
        }
        result.measures[m] = dynamic;
        previous = dynamic;
    }
    return result;
}

// How a note struck in measure m with `velocity` is written: played notes well
// above their measure's dynamic are accented (marcato when far above), well
// below it ghost notes.
Loudness loudnessOf(int velocity, const StaffLoudness& staff, std::size_t m) {
    if (staff.written || !staff.measures[m]) {
        return Loudness{.dynamic = dynamicFor(velocity)};
    }
    Loudness result{.dynamic = *staff.measures[m]};
    const int above = velocity - core::dynamicVelocity(result.dynamic);
    if (above >= kMarcatoFrom) {
        result.accent = core::Accent::Marcato;
    } else if (above >= kAccentFrom) {
        result.accent = core::Accent::Accent;
    } else if (above <= -kGhostFrom) {
        result.ghost = true;
    }
    return result;
}

constexpr int notationVelocity(const Loudness& heard) noexcept {
    return core::accentedVelocity(core::dynamicVelocity(heard.dynamic), heard.accent, heard.ghost);
}

bool exactTickMatch(std::int64_t tick, std::int64_t ticksPerWhole, const Fraction& whole) noexcept {
    constexpr std::int64_t kSafeTick = std::int64_t{1} << 40;
    if (tick >= 0 && tick <= kSafeTick && whole.numerator() >= 0 &&
        whole.numerator() <= kSafeTick && whole.denominator() <= (1LL << 16)) {
        return tick * whole.denominator() == whole.numerator() * ticksPerWhole;
    }
    return Fraction(tick, ticksPerWhole) == whole;
}

core::NoteTiming noteTimingOf(std::int64_t rawStartTick, std::int64_t rawEndTick,
                              const Fraction& writtenStartWhole, const Fraction& writtenLenWholes,
                              int division, bool percussion) {
    core::NoteTiming timing;
    const std::int64_t ticksPerWhole = 4 * std::int64_t{division};
    if (!exactTickMatch(rawStartTick, ticksPerWhole, writtenStartWhole)) {
        const Fraction deltaWhole = Fraction(rawStartTick, ticksPerWhole) - writtenStartWhole;
        constexpr std::int64_t kMaxWholeOffset =
            core::NoteTiming::kMaxStartOffset / core::NoteTiming::kTicksPerWhole;
        if (deltaWhole <= Fraction(-kMaxWholeOffset)) {
            timing.startOffset = -core::NoteTiming::kMaxStartOffset;
        } else if (deltaWhole >= Fraction(kMaxWholeOffset)) {
            timing.startOffset = core::NoteTiming::kMaxStartOffset;
        } else {
            const long long deltaTicks = std::llround(
                deltaWhole.toDouble() * static_cast<double>(core::NoteTiming::kTicksPerWhole));
            timing.startOffset = static_cast<std::int16_t>(std::clamp<long long>(
                deltaTicks, -core::NoteTiming::kMaxStartOffset, core::NoteTiming::kMaxStartOffset));
        }
    }
    if (!percussion && rawEndTick > rawStartTick) {
        const std::int64_t rawLen = rawEndTick - rawStartTick;
        if (!exactTickMatch(rawLen, ticksPerWhole, writtenLenWholes)) {
            constexpr double kMaxSafeTicks = 1e12;
            const double rawTicksD = static_cast<double>(rawLen) *
                                     static_cast<double>(core::NoteTiming::kTicksPerQuarter) /
                                     static_cast<double>(division);
            const double writtenTicksD =
                writtenLenWholes.toDouble() * static_cast<double>(core::NoteTiming::kTicksPerWhole);
            const long long rawLenTicks = rawTicksD >= kMaxSafeTicks
                                              ? core::NoteTiming::kMaxLength + 1LL
                                              : std::llround(rawTicksD);
            const long long writtenLenTicks = writtenTicksD >= kMaxSafeTicks
                                                  ? core::NoteTiming::kMaxLength + 1LL
                                                  : std::llround(writtenTicksD);
            if (rawLenTicks > 0 && rawLenTicks != writtenLenTicks) {
                timing.playedLength = static_cast<std::uint16_t>(
                    std::clamp<long long>(rawLenTicks, 1, core::NoteTiming::kMaxLength));
            }
        }
    }
    return timing;
}

// Writes one voice's chords into the staff's measures, with rests between them
// and ties where a chord is cut by a barline or a beat.
// Writes a voice's chords into `staff`, each note on its string where it has
// one and the fret there lies on the neck; the others are given one at the end
// (detail::giveMissingStrings()).
void writeVoice(const std::vector<Chord>& chords, std::size_t voiceIndex, bool percussion,
                const std::vector<MeasureInfo>& measures, const std::set<std::size_t>& retuned,
                const Grids& grids, const StaffLoudness& loudness, int division, core::Staff& staff,
                detail::SharedBudget::Local& budget) {
    std::size_t next = 0;
    // The tuning in force at a measure: the last change at or before it, found
    // among the few measures that hold one (staff.tuningAt() would look back
    // through every measure).
    const auto tuningAt = [&](std::size_t m) -> const core::Tuning* {
        const auto after = retuned.upper_bound(m);
        if (after == retuned.begin()) {
            return staff.tuning() ? &*staff.tuning() : nullptr;
        }
        return &*std::as_const(staff).measure(*std::prev(after)).tuning;
    };
    // The work follows the chords, not the measures: a measure with none stays
    // a measure rest, and the loop jumps over the empty stretches to the
    // measure of the next chord and stops after the last (a far event in a
    // small file is a hundred thousand measures).
    for (std::size_t m = 0; m < measures.size() && next < chords.size(); ++m) {
        const MeasureInfo& measure = measures[m];
        while (next < chords.size() && chords[next].end <= measure.start) {
            ++next;
        }
        if (next >= chords.size()) {
            break;
        }
        if (chords[next].start >= measure.end()) {
            const std::size_t target = measureAt(measures, chords[next].start);
            if (target > m + 1) {
                m = target - 1;
            }
            continue; // nothing here: an empty voice (a measure rest)
        }
        const core::Tuning* tuning = tuningAt(m);
        std::vector<Fraction> points;
        for (std::size_t c = next; c < chords.size() && chords[c].start < measure.end(); ++c) {
            points.push_back(std::max(chords[c].start, measure.start) - measure.start);
            points.push_back(std::min(chords[c].end, measure.end()) - measure.start);
        }
        const std::vector<int> subdivisions = voiceSubdivisions(measure, points, grids);
        auto& beats = staff.measure(m).voices[voiceIndex].beats;
        Fraction position = measure.start;
        const auto rests = [&](const Fraction& until) {
            for (const Duration& d : spellRhythm(measure, subdivisions, position - measure.start,
                                                 until - measure.start, true)) {
                budget.shared().checkBeatsPerVoice(beats.size() + 1);
                budget.addBeats(1);
                beats.push_back(Beat{.duration = d});
            }
            position = until;
        };
        for (std::size_t c = next; c < chords.size() && chords[c].start < measure.end(); ++c) {
            const Chord& chord = chords[c];
            const Fraction start = std::max(chord.start, measure.start);
            const Fraction end = std::min(chord.end, measure.end());
            if (start > position) {
                rests(start);
            }
            bool tied = chord.start < measure.start;
            const std::size_t struck = measureAt(measures, chord.start);
            if (!tied) { // its first measure: a note never released costs a beat in each
                budget.shared().checkMeasuresPerNote(measureAt(measures, chord.end) - struck + 1);
            }
            for (const Duration& d : spellRhythm(measure, subdivisions, start - measure.start,
                                                 end - measure.start, false)) {
                budget.shared().checkBeatsPerVoice(beats.size() + 1);
                budget.addBeats(1);
                budget.shared().checkNotesPerBeat(chord.notes.size());
                budget.addNotes(chord.notes.size());
                Beat beat{.duration = d};
                for (const auto& [key, velocity, string, pedal, palm, rawStart, rawEnd] :
                     chord.notes) {
                    Note note = percussion ? core::drumNoteOfKey(key)
                                           : Note{.pitch = measure.key.spell(key)};
                    if (pedal.isSet()) {
                        note.drumArticulation = 42; // whichever hi-hat the pedal makes it
                        core::setHatPedal(note, pedal);
                    }
                    if (string > 0 && tuning != nullptr) {
                        if (const auto fret = tuning->fretFor(string, key, staff.capo())) {
                            note.position = core::FretPosition{
                                .string = string, .fret = static_cast<std::int8_t>(*fret)};
                        }
                    }
                    if (staff.isFretted()) { // on any other it is not a palm
                        note.effects.palmMute = core::PalmMute::ofController(palm);
                    }
                    note.effects.tiedFromPrevious = tied;
                    const Loudness heard = loudnessOf(velocity, loudness, struck);
                    note.effects.dynamic = heard.dynamic;
                    if (!tied) { // a tied note only sustains (ADR-0306)
                        note.effects.accent = heard.accent;
                        note.effects.ghost = heard.ghost;
                        note.effects.timing =
                            noteTimingOf(rawStart, rawEnd, chord.start, chord.end - chord.start,
                                         division, percussion);
                    }
                    const int playedVelocity = core::clampVelocity(velocity);
                    if (playedVelocity != notationVelocity(heard)) {
                        note.effects.velocity = {.mode = core::VelocityMode::Value,
                                                 .value = static_cast<std::int8_t>(playedVelocity)};
                    }
                    beat.notes.push_back(note);
                }
                beats.push_back(std::move(beat));
                tied = true;
            }
            position = end;
        }
        if (position < measure.end()) {
            rests(measure.end());
        }
    }
}

// ---- Tracks -------------------------------------------------------------------

const core::InstrumentPreset& presetFor(core::InstrumentKind kind, int program) {
    using core::InstrumentKind;
    for (const core::InstrumentPreset& preset : core::instrumentPresets()) {
        if (preset.kind == kind && preset.midiProgram == program &&
            kind != InstrumentKind::Percussion) {
            return preset;
        }
    }
    switch (kind) {
    case InstrumentKind::Percussion:
        return *core::findInstrumentPreset("drum-kit");
    case InstrumentKind::Keyboard:
        return *core::findInstrumentPreset("piano");
    case InstrumentKind::Fretted:
        return *core::findInstrumentPreset(program >= 32 ? "electric-bass" : "electric-guitar");
    case InstrumentKind::Pitched:
        break;
    }
    return *core::findInstrumentPreset("voice");
}

bool isPedal(int key) {
    return key == 35 || key == 36 || key == 44; // bass drums and pedal hi-hat
}

// Drum hits last until the next hit of their voice, within their beat.
std::vector<PlacedNote> drumHits(std::vector<PlacedNote> hits,
                                 const std::vector<MeasureInfo>& measures) {
    std::ranges::stable_sort(hits, [](const PlacedNote& a, const PlacedNote& b) {
        return std::tie(a.start, a.key) < std::tie(b.start, b.key);
    });
    for (std::size_t i = 0; i < hits.size(); ++i) {
        const auto measure =
            std::prev(std::ranges::upper_bound(measures, hits[i].start, {}, &MeasureInfo::start));
        const Fraction beat = measure->beat();
        const Fraction beatEnd =
            measure->start + floorTo(hits[i].start - measure->start, beat) + beat;
        Fraction end = std::min(beatEnd, measure->end());
        for (std::size_t j = i + 1; j < hits.size(); ++j) {
            if (hits[j].start > hits[i].start) {
                end = std::min(end, hits[j].start);
                break;
            }
        }
        hits[i].end = end;
    }
    return hits;
}

// The track a source becomes, without notes: name, instrument and staves.
core::Track trackFor(const Source& source) {
    const bool percussion = source.channel == detail::kPercussionChannel;
    // A guitar's strings make a fretted track (ADR-0257); without a program,
    // an electric guitar's or bass's, by the clef its strings call for.
    const core::InstrumentPreset* strung = nullptr;
    if (source.tuning && !source.program) {
        const bool bass = core::frettedClef(*source.tuning) == core::Clef::Bass8vb;
        strung = core::findInstrumentPreset(bass ? "electric-bass" : "electric-guitar");
    }
    const int program = strung != nullptr ? strung->midiProgram : source.program.value_or(0);
    const core::InstrumentKind kind =
        source.tuning ? core::InstrumentKind::Fretted : detail::kindForProgram(program, percussion);
    const core::InstrumentPreset& preset = strung != nullptr ? *strung : presetFor(kind, program);

    std::string instrumentName = source.instrumentName;
    if (instrumentName.empty()) {
        instrumentName = percussion ? std::string(preset.name)
                                    : std::string(core::generalMidiName(core::clampMidi(program)));
    }
    const std::string name = source.trackName.empty() ? instrumentName : source.trackName;

    const core::Track shape = core::Track::fromPreset(preset);
    const bool matchingPreset = preset.kind == kind && preset.midiProgram == program;
    core::Instrument instrument{
        .name = instrumentName,
        .kind = kind,
        .midiProgram = program,
        .writtenOffset =
            matchingPreset || kind != core::InstrumentKind::Pitched ? preset.writtenOffset : 0};
    std::vector<core::Staff> staves;
    for (std::size_t s = 0; s < shape.staffCount(); ++s) {
        staves.push_back(shape.staff(s));
    }
    if (kind == core::InstrumentKind::Pitched && (!matchingPreset || staves.size() > 1)) {
        // No preset, or one of two staves, which a melody does not fill: one
        // staff in the clef that suits the notes.
        long long sum = 0;
        for (const RawNote& note : source.notes) {
            sum += note.key;
        }
        const bool low =
            !source.notes.empty() && sum < 60LL * static_cast<long long>(source.notes.size());
        staves = {core::Staff(low ? core::Clef::Bass : core::Clef::Treble)};
    }
    if (source.tuning) {
        for (core::Staff& staff : staves) {
            staff.setTuning(source.tuning, source.capo);
        }
    } else if (kind == core::InstrumentKind::Fretted && !source.notes.empty()) {
        // A guitar's or a bass's first tuning that holds its notes: a drop D's
        // or a seventh string's lie under the usual one.
        const std::vector<core::Tuning>& known = tuningsToTry(isBassProgram(program));
        const auto [low, high] = std::ranges::minmax(source.notes, {}, &RawNote::key);
        const auto holds = [&](const core::Tuning& tuning) {
            return tuning.openString(tuning.stringCount()).midiNumber() <= low.key &&
                   high.key <= tuning.openString(1).midiNumber() + core::Tuning::kMaxFret;
        };
        for (core::Staff& staff : staves) {
            if (!staff.tuning() || holds(*staff.tuning())) {
                continue;
            }
            if (const auto fits = std::ranges::find_if(known, holds); fits != known.end()) {
                staff.setTuning(*fits, staff.capo());
            }
        }
    }
    core::Track track(name, instrument, std::move(staves));
    core::TrackMix mix;
    if (source.volume) {
        mix.volume = mixValueOf(core::MixParameter::Volume, *source.volume);
    }
    if (source.pan) {
        mix.pan = mixValueOf(core::MixParameter::Pan, *source.pan);
    }
    track.setMix(mix);
    if (source.reverb) {
        track.setSends({.reverb = detail::sendOf(*source.reverb, 127)});
    }
    return track;
}

// A source's volume, pan, reverb send and program set after its first note, where they
// happen in the measures (ADR-0191, ADR-0208), in the order sent: core settles
// them (detail::settleMix()). Before the first measure they change nothing.
std::vector<core::MixChange> mixChangesOf(const Source& source,
                                          const std::vector<MeasureInfo>& measures, int division) {
    std::vector<core::MixChange> changes;
    changes.reserve(source.mix.size());
    for (const MixControl& control : source.mix) {
        const Fraction at(control.tick, 4 * std::int64_t{division});
        const auto after = std::ranges::upper_bound(measures, at, {}, &MeasureInfo::start);
        if (after == measures.begin()) {
            continue;
        }
        const auto m = static_cast<std::size_t>(std::distance(measures.begin(), after) - 1);
        changes.push_back({.measure = m,
                           .offset = at - measures[m].start,
                           .parameter = control.parameter,
                           .value = mixValueOf(control.parameter, control.value),
                           .gradual = false});
    }
    return changes;
}

// Writes a source's notes into its track, whose staves have the song's measures.
// Touches nothing else, so tracks can be written on several threads.
/// Puts each syllable on the beat its note starts in `staff`, as the first
/// verse (ADR-0084): the beat of the first voice that has a note there.
void placeLyrics(core::Staff& staff, const std::vector<SungSyllable>& lyrics, const Grids& grids,
                 const std::vector<MeasureInfo>& measures, const std::string& name,
                 Warnings& warnings) {
    const Fraction songEnd = measures.back().end();
    for (const SungSyllable& sung : lyrics) {
        const Fraction at = grids.snap(sung.start);
        if (at >= songEnd) {
            continue;
        }
        const std::size_t m = measureAt(measures, at);
        const Fraction offset = at - measures[m].start;
        core::Measure& measure = staff.measure(m);
        Beat* target = nullptr;
        for (core::Voice& voice : measure.voices) {
            Fraction start;
            for (Beat& beat : voice.beats) {
                if (start == offset && !beat.isRest()) {
                    target = &beat;
                    break;
                }
                start += beat.duration.length();
                if (start > offset) {
                    break;
                }
            }
            if (target != nullptr) {
                break;
            }
        }
        if (target == nullptr) {
            warnings.add(name, "lyrics off the notes dropped", m);
        } else if (target->lyrics) {
            warnings.add(name, "lyrics sharing a note dropped", m); // snapped together
        } else {
            target->lyrics = core::SharedOptional(std::vector<Syllable>{sung.syllable});
        }
    }
}

// A pedalling on the written time line: where the pedal goes down and comes
// up, on the grid of the staff that has it nearest to where it was played.
struct PlacedPedalling {
    Fraction down;
    Fraction up;
};

/// Puts the beats that hold the pedallings, in order, under the sustain pedal
/// (ADR-0092): in each measure those of the lowest staff with notes, or of any
/// staff where that one's cannot (markPedalPresses()).
void markPedals(core::Track& track, const std::vector<PlacedPedalling>& pedals,
                const std::vector<MeasureInfo>& measures, Warnings& warnings) {
    bool held = false;
    std::size_t first = 0; // the first pedalling not over yet
    for (std::size_t m = 0; m < measures.size(); ++m) {
        const Fraction start = measures[m].start;
        const Fraction end = measures[m].end();
        while (first < pedals.size() && pedals[first].up <= start) {
            ++first;
        }
        std::vector<detail::PedalPress> presses;
        for (std::size_t i = first; i < pedals.size() && pedals[i].down < end; ++i) {
            presses.push_back({.down = std::max(pedals[i].down, start) - start,
                               .up = std::min(pedals[i].up, end) - start,
                               .goesOn = pedals[i].down < start});
        }
        if (presses.empty()) {
            held = false;
            continue;
        }
        std::vector<core::Measure*> staves;
        for (std::size_t s = track.staffCount(); s-- > 0;) {
            staves.push_back(&track.staff(s).measure(m));
        }
        const detail::MarkedPedal marked =
            detail::markPedalPresses(staves, std::move(presses), held);
        held = marked.held;
        if (!marked.asWritten) {
            warnings.add(track.name(), "sustain pedal moved to where a beat starts or ends", m);
        }
    }
}

void writeNotes(core::Track& result, const Source& source, const std::vector<MeasureInfo>& measures,
                int division, Warnings& warnings, detail::SharedBudget& sharedBudget) {
    if (measures.empty()) {
        return;
    }
    detail::SharedBudget::Local localBudget(sharedBudget);
    const bool percussion = source.channel == detail::kPercussionChannel;
    const std::string& name = result.name();

    const Fraction songEnd = measures.back().end();
    const std::size_t staffCount = result.staffCount();
    // Keyboards are split at middle C; each staff gets its own grids.
    const auto staffOf = [staffCount](int key) -> std::size_t {
        return staffCount == 2 && key < 60 ? 1 : 0;
    };
    std::vector<std::vector<RawNote>> raws(staffCount);
    for (const RawNote& raw : source.notes) {
        raws[staffOf(raw.key)].push_back(raw);
    }
    std::vector<std::vector<SungSyllable>> lyrics(staffCount);
    for (const SungSyllable& sung : source.lyrics) {
        lyrics[staffOf(sung.key)].push_back(sung);
    }
    std::vector<PlacedPedalling> pedals(source.pedals.size());
    bool shortened = false;
    // The measures of each staff that carry a change of tuning, in order.
    std::vector<std::set<std::size_t>> retuned(staffCount);
    // A guitar's later tunings, from the measure each falls in (ADR-0257).
    for (const auto& [tick, tuning] : source.retunings) {
        const Fraction at(tick, 4 * std::int64_t{division});
        if (at >= songEnd) {
            continue;
        }
        const std::size_t m = measureAt(measures, at);
        for (std::size_t s = 0; s < staffCount; ++s) {
            core::Staff& staff = result.staff(s);
            if (!staff.isFretted()) {
                continue;
            }
            if (tuning.stringCount() != staff.tuning()->stringCount()) {
                warnings.add(name, "tuning changes to another number of strings dropped", m);
                break;
            }
            const auto after = retuned[s].upper_bound(m);
            const core::Tuning& inForce =
                after == retuned[s].begin()
                    ? *staff.tuning()
                    : *std::as_const(staff).measure(*std::prev(after)).tuning;
            if (inForce != tuning) {
                staff.measure(m).tuning = core::SharedOptional<core::Tuning>(tuning);
                retuned[s].insert(m);
            }
        }
    }
    for (std::size_t s = 0; s < staffCount; ++s) {
        Grids grids(measures, division);
        for (const RawNote& note : raws[s]) {
            grids.addPoint(note.start, 1.0);
            if (!percussion) {
                grids.addPoint(note.end, 0.0); // exact grids hold it; played grids ignore it
            }
        }
        grids.choose();
        if (percussion) {
            std::array<std::vector<PlacedNote>, 2> hands{}; // hands and feet
            for (const RawNote& raw : raws[s]) {
                const Fraction start = grids.snapAttack(raw.start);
                if (start < songEnd) {
                    hands[isPedal(raw.key) ? 1 : 0].push_back({.start = start,
                                                               .key = raw.key,
                                                               .velocity = raw.velocity,
                                                               .pedal = raw.pedal,
                                                               .rawStart = raw.start,
                                                               .rawEnd = raw.end});
                }
            }
            std::vector<Strike> strikes;
            for (const auto& hand : hands) {
                for (const PlacedNote& hit : hand) {
                    strikes.push_back({.start = hit.start, .velocity = hit.velocity});
                }
            }
            const StaffLoudness loudness = staffLoudness(strikes, measures);
            for (std::size_t v = 0; v < hands.size(); ++v) {
                const Voices placed =
                    assignVoices(drumHits(std::move(hands[v]), measures), shortened);
                writeVoice(placed[0], v, true, measures, retuned[s], grids, loudness, division,
                           result.staff(s), localBudget);
            }
            continue;
        }
        std::vector<PlacedNote> notes;
        notes.reserve(raws[s].size());
        for (const RawNote& raw : raws[s]) {
            PlacedNote note{.start = grids.snapAttack(raw.start),
                            .key = raw.key,
                            .velocity = raw.velocity,
                            .string = raw.string,
                            .palm = raw.palm,
                            .rawStart = raw.start,
                            .rawEnd = raw.end};
            if (note.start >= songEnd) {
                continue;
            }
            note.end = std::min(grids.snap(raw.end), songEnd);
            if (note.end <= note.start) {
                note.end = std::min(note.start + grids.unitAt(note.start), songEnd);
            }
            notes.push_back(note);
        }
        std::vector<Strike> strikes;
        strikes.reserve(notes.size());
        for (const PlacedNote& note : notes) {
            strikes.push_back({.start = note.start, .velocity = note.velocity});
        }
        const StaffLoudness loudness = staffLoudness(strikes, measures);
        const Voices placed = assignVoices(std::move(notes), shortened);
        for (std::size_t v = 0; v < placed.size(); ++v) {
            writeVoice(placed[v], v, false, measures, retuned[s], grids, loudness, division,
                       result.staff(s), localBudget);
        }
        placeLyrics(result.staff(s), lyrics[s], grids, measures, name, warnings);
        const auto snapNearer = [&](Fraction& at, std::int64_t tick) {
            const Fraction raw(tick, 4 * std::int64_t{division});
            const auto away = [&raw](const Fraction& from) {
                return from < raw ? raw - from : from - raw;
            };
            const Fraction snapped = std::min(grids.snap(tick), songEnd);
            if (s == 0 || away(snapped) < away(at)) {
                at = snapped;
            }
        };
        for (std::size_t i = 0; i < pedals.size(); ++i) {
            snapNearer(pedals[i].down, source.pedals[i].down);
            snapNearer(pedals[i].up, source.pedals[i].up);
        }
    }
    localBudget.flush();
    if (!percussion) {
        std::erase_if(pedals, [](const PlacedPedalling& pedal) { return pedal.down >= pedal.up; });
        markPedals(result, pedals, measures, warnings);
    }
    if (shortened) {
        warnings.add(name, "notes overlapping more than four voices shortened");
    }
}

// The tempo events at their places in the measures, for core to settle
// (ADR-0393): the one at the start is the song's, those after the last
// measure change nothing.
std::vector<core::ReadTempo>
tempoChangesOf(const Gathered& in, const std::vector<MeasureInfo>& measures, int division) {
    std::vector<core::ReadTempo> read;
    read.reserve(in.tempos.size());
    for (const auto& tempo : in.tempos) {
        const Fraction when(tempo.tick, 4 * std::int64_t{division});
        std::size_t measure = 0;
        Fraction offset;
        if (when != Fraction(0)) {
            if (measures.empty() || when >= measures.back().end()) {
                continue; // after the last note
            }
            const auto after = std::ranges::upper_bound(measures, when, {}, &MeasureInfo::start);
            measure = static_cast<std::size_t>(std::distance(measures.begin(), after)) - 1;
            offset = when - measures[measure].start;
        }
        read.push_back({.measure = measure,
                        .offset = offset,
                        .bpm = detail::bpmFromMicroseconds(tempo.value)});
    }
    return read;
}

std::expected<ImportResult, FormatError> importParsed(const MidiFile& file, Warnings& warnings,
                                                      const MidiOptions& options,
                                                      const detail::ImportBudget& budget) {
    detail::BudgetCounter gatherBudget(budget, "MIDI");
    Gathered gathered = gather(file, warnings, gatherBudget);
    assignLyrics(gathered, file.division, warnings);
    const std::vector<MeasureInfo> measures =
        layMeasures(gathered, file.division, warnings, budget);

    std::vector<core::Track> tracks;
    tracks.reserve(gathered.sources.size());
    std::size_t totalStaves = 0;
    std::size_t notes = 0;
    gatherBudget.checkTracks(gathered.sources.size());
    for (const Source& source : gathered.sources) {
        core::Track track = trackFor(source);
        gatherBudget.checkStavesPerTrack(track.staffCount());
        totalStaves += track.staffCount();
        tracks.push_back(std::move(track));
        notes += source.notes.size();
    }
    detail::checkTrackStaffMeasures("MIDI", totalStaves, measures.size(), budget);

    ImportResult result;
    Song& song = result.song;
    song.info().title = gathered.title;
    song.info().copyright = gathered.copyright;
    if (!gathered.karaoke.empty()) { // a karaoke file's title and artist
        song.info().title = gathered.karaoke[0];
        if (gathered.karaoke.size() > 1) {
            song.info().artist = gathered.karaoke[1];
        }
    }
    song.appendMeasures(measures.size());
    for (std::size_t m = 0; m < measures.size(); ++m) {
        core::MeasureHeader& header = song.measureHeader(m);
        header.timeSignature = measures[m].time;
        header.keySignature = measures[m].key;
        header.section = std::move(measures[m].section);
    }
    detail::settleTempos(song, tempoChangesOf(gathered, measures, file.division), warnings);
    for (core::Track& track : tracks) {
        song.addTrack(std::move(track));
    }

    // Each track's notes depend only on its source and the measures: written on
    // several threads into their own tracks, warnings merged in track order.
    const std::size_t sources = gathered.sources.size();
    detail::SharedBudget writeBudget(budget, "MIDI");
    std::vector<Warnings> trackWarnings(sources);
    const auto write = [&](std::size_t i) {
        writeNotes(song.track(i), gathered.sources[i], measures, file.division, trackWarnings[i],
                   writeBudget);
    };
    constexpr std::size_t kParallelNotes = 20'000; // measured on the benchmark song
    detail::forEachIndex(
        0, sources, detail::threadsFor(options.threads, notes, kParallelNotes, sources), write);
    for (const Warnings& track : trackWarnings) {
        warnings.append(track);
    }
    for (std::size_t i = 0; i < sources; ++i) {
        if (!gathered.sources[i].mix.empty() && !measures.empty()) {
            detail::settleMix(song, i, mixChangesOf(gathered.sources[i], measures, file.division),
                              warnings);
        }
    }
    for (std::size_t i = 0; i < sources; ++i) {
        // What MIDI's effect controllers hold that the song has no place for.
        const Source& source = gathered.sources[i];
        if (source.chorus) {
            warnings.add(song.track(i).name(), "chorus send dropped");
        }
    }
    detail::addReverbForSends(song);
    result.warnings = warnings.losses();
    return result;
}

} // namespace

std::expected<ImportResult, FormatError> importMidi(std::span<const std::uint8_t> bytes,
                                                    const MidiOptions& options) {
    return detail::finishImport("MIDI", [&]() -> std::expected<ImportResult, FormatError> {
        Warnings warnings;
        auto file = detail::readSmf(bytes, warnings, detail::kDefaultImportBudget);
        if (!file) {
            return std::unexpected(file.error());
        }
        detail::followPlayedBeat(*file, warnings);
        return importParsed(*file, warnings, options, detail::kDefaultImportBudget);
    });
}

std::expected<ImportResult, FormatError> importMidiFile(const std::filesystem::path& path,
                                                        const MidiOptions& options) {
    return detail::readFile(path, detail::kDefaultImportBudget.maxFileBytes)
        .and_then([&options](const std::vector<std::uint8_t>& bytes) {
            return importMidi(bytes, options);
        });
}

} // namespace ghostnote::io
