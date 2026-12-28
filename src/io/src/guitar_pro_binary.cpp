// SPDX-License-Identifier: AGPL-3.0-or-later
// Guitar Pro 3, 4 and 5 import (ADR-0010). These versions keep the score as a
// little-endian binary stream: the song's information, a header per measure, the
// tracks, then every track's content measure by measure. The format has no
// public specification; this reader follows the structure of the files.
#include "guitar_pro_binary.hpp"

#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/lyrics.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/validation.hpp>

#include "chord_pool.hpp"
#include "gp_directions.hpp"
#include "gp_rig.hpp"
#include "import_budget.hpp"
#include "import_sends.hpp"
#include "key_index.hpp"
#include "midi_shared.hpp"
#include "mix_settling.hpp"
#include "read_colours.hpp"
#include "tempo_settling.hpp"
#include "warnings.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <format>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::io::detail {

namespace {

using core::Accent;
using core::Beat;
using core::BendCurve;
using core::BendPoint;
using core::ChordDiagram;
using core::ChordSymbol;
using core::Clef;
using core::Duration;
using core::Dynamic;
using core::Finger;
using core::Fraction;

using core::HarmonicKind;
using core::Instrument;
using core::InstrumentKind;
using core::KeyMode;
using core::KeySignature;
using core::Measure;
using core::MeasureHeader;
using core::Note;
using core::NoteValue;
using core::Pitch;
using core::SlideIn;
using core::SlideOut;
using core::Song;
using core::Staff;
using core::TimeSignature;
using core::TripletFeel;
using core::Tuning;
using core::Tuplet;
using core::Vibrato;
using core::Voice;

constexpr int kStrings = 7; // every track has room for seven strings
// Keyboards on a grand staff (ADR-0075): split at middle C, given to those
// whose notes reach below F3 (four ledger lines under the treble staff) and
// above G4 (three over the bass staff).
constexpr int kMiddleC = 60;
constexpr int kLowestForTreble = 53;
constexpr int kHighestForBass = 67;

// ---- Text ------------------------------------------------------------------------

void appendUtf8(std::string& out, char32_t code) {
    if (code < 0x80) {
        out += static_cast<char>(code);
    } else if (code < 0x800) {
        out += static_cast<char>(0xC0U | (code >> 6U));
        out += static_cast<char>(0x80U | (code & 0x3FU));
    } else {
        out += static_cast<char>(0xE0U | (code >> 12U));
        out += static_cast<char>(0x80U | ((code >> 6U) & 0x3FU));
        out += static_cast<char>(0x80U | (code & 0x3FU));
    }
}

/// Guitar Pro writes text in Windows-1252: Latin-1 with printable characters
/// in 0x80-0x9F.
std::string utf8FromWindows1252(std::span<const std::uint8_t> bytes) {
    static constexpr std::array<char16_t, 32> kHigh{
        0x20AC, 0xFFFD, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
        0x2039, 0x0152, 0xFFFD, 0x017D, 0xFFFD, 0xFFFD, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
        0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0xFFFD, 0x017E, 0x0178};
    std::string text;
    text.reserve(bytes.size());
    for (const std::uint8_t byte : bytes) {
        if (byte == 0) {
            continue; // padding
        }
        appendUtf8(text,
                   byte >= 0x80 && byte < 0xA0 ? char32_t{kHigh[byte - 0x80U]} : char32_t{byte});
    }
    return text;
}

std::string trimmed(std::string text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return {};
    }
    const auto last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

// ---- Bytes -----------------------------------------------------------------------

class ByteReader {
public:
    explicit ByteReader(std::span<const std::uint8_t> bytes) : bytes_(bytes) {}

    [[nodiscard]] std::size_t position() const noexcept { return at_; }
    [[nodiscard]] bool atEnd() const noexcept { return at_ == bytes_.size(); }

    std::uint8_t u8() {
        need(1);
        return bytes_[at_++];
    }

    std::int8_t i8() { return static_cast<std::int8_t>(u8()); }

    std::int16_t i16() {
        need(2);
        const auto value = static_cast<std::uint16_t>(bytes_[at_] | (bytes_[at_ + 1] << 8U));
        at_ += 2;
        return static_cast<std::int16_t>(value);
    }

    std::int32_t i32() {
        need(4);
        std::uint32_t value = 0;
        for (std::size_t i = 4; i > 0; --i) {
            value = (value << 8U) | bytes_[at_ + i - 1];
        }
        at_ += 4;
        return static_cast<std::int32_t>(value);
    }

    bool flag() { return u8() != 0; }

    void skip(std::size_t count) {
        need(count);
        at_ += count;
    }

    /// A length byte, then a field of `size` bytes that holds the characters.
    std::string byteString(std::size_t size) {
        const std::size_t length = std::min<std::size_t>(u8(), size);
        std::string result = text(length);
        skip(size - length);
        return result;
    }

    /// `length` characters.
    std::string text(std::size_t length) {
        need(length);
        std::string result = utf8FromWindows1252(bytes_.subspan(at_, length));
        at_ += length;
        return result;
    }

    /// The field's size as a 32-bit number, then a length byte and the
    /// characters.
    std::string intByteString() {
        const std::size_t start = at_;
        const std::int32_t size = i32();
        if (size < 1) {
            throw FormatError{
                std::format("Guitar Pro: damaged file: bad text size at byte {}", start)};
        }
        const auto field = static_cast<std::size_t>(size);
        need(field);
        const std::size_t length = std::min<std::size_t>(bytes_[at_], field - 1);
        std::string text = utf8FromWindows1252(bytes_.subspan(at_ + 1, length));
        at_ += field;
        return text;
    }

    /// A 32-bit length, then the characters.
    std::string intString() {
        const std::size_t start = at_;
        const std::int32_t size = i32();
        if (size < 0) {
            throw FormatError{
                std::format("Guitar Pro: damaged file: bad text size at byte {}", start)};
        }
        const auto length = static_cast<std::size_t>(size);
        need(length);
        std::string text = utf8FromWindows1252(bytes_.subspan(at_, length));
        at_ += length;
        return text;
    }

    /// A count read as a 32-bit number, refused when negative or above `limit`.
    std::size_t count(std::size_t limit, std::string_view what) {
        const std::size_t start = at_;
        const std::int32_t value = i32();
        if (value < 0) {
            throw FormatError{
                std::format("Guitar Pro: damaged file: {} {} at byte {}", value, what, start)};
        }
        if (static_cast<std::size_t>(value) > limit) {
            throw FormatError{
                std::format("Guitar Pro: damaged file: {} {} at byte {} (exceeds limit of {})",
                            value, what, start, limit)};
        }
        return static_cast<std::size_t>(value);
    }

private:
    void need(std::size_t count) const {
        if (count > bytes_.size() - at_) {
            throw FormatError{
                std::format("Guitar Pro: damaged file: it ends early (byte {})", bytes_.size())};
        }
    }

    std::span<const std::uint8_t> bytes_;
    std::size_t at_ = 0;
};

// ---- Values ----------------------------------------------------------------------

/// Bends and whammy-bar curves: positions count to 60 over the note, values
/// are hundredths of a tone (100 = a full step).
constexpr int kBendPositions = 60;

Dynamic dynamicFor(int code) {
    // 1 (ppp) to 8 (fff); notes without one are played forte.
    return static_cast<Dynamic>(std::clamp(code, 1, 8) - 1);
}

/// The written value of a grace note: 1 a thirty-second, 2 a twenty-fourth
/// (a sixteenth triplet), 3 a sixteenth.
Duration graceDuration(int code) {
    switch (code) {
    case 2:
        return Duration(NoteValue::Sixteenth, 0, core::Tuplet(3, 2));
    case 3:
        return Duration(NoteValue::Sixteenth);
    default:
        return Duration(NoteValue::ThirtySecond);
    }
}

/// A grace note as Guitar Pro 3-5 store it, on the note it leads into.
struct GraceRead {
    int fret = 0;
    int dynamic = 6;
    int transition = 0; // 0 none, 1 slide, 2 bend, 3 hammer
    Duration duration;
    bool dead = false;
    bool onBeat = false;
};

std::optional<NoteValue> tremoloSpeed(int code) {
    switch (code) {
    case 1:
        return NoteValue::Eighth;
    case 2:
        return NoteValue::Sixteenth;
    case 3:
        return NoteValue::ThirtySecond;
    default:
        return std::nullopt;
    }
}

/// What every note of a beat gets from the beat's effects.
struct NoteDefaults {
    Vibrato vibrato = Vibrato::None;
    HarmonicKind harmonic = HarmonicKind::None; // Guitar Pro 3 keeps harmonics per beat
};

/// What a note leaves for the next note on its string, in one voice.
struct StringState {
    int fret = -1;             // the last fret played, for ties that do not repeat it
    bool legatoToNext = false; // a hammer-on or pull-off starts here
};

// One of the 64 MIDI channels of the song's channel table.
struct ChannelData {
    int program = 0;
    int volume = 13; // 0 to 16
    int balance = 8; // 0 (left) to 16 (right)
    // Chorus, reverb, phaser and tremolo, each from 0 to 16 (ADR-0347).
    std::array<int, 4> effects{};
};

constexpr std::size_t kReverbEffect = 1; // the place of the reverb among those four
// GP5 stores signed tenths with the slider direction inverted. The
// native equalizer offers a bell for each band and a separate output gain.
template <std::size_t N>
void addEqualizer(std::vector<core::Effect>& chain, const std::array<int, N>& sliders) {
    if (std::ranges::all_of(sliders, [](int level) { return level == 0; })) {
        return;
    }
    static constexpr std::array<double, 10> centres{31.5, 63,   125,  250,  500,
                                                    1000, 2000, 4000, 8000, 16000};
    static constexpr std::array<double, 3> tone{100, 800, 4000};
    using E = core::EqParameter;
    auto eq = core::Effect::of(core::EffectKind::Equalizer);
    eq.values[E::kOutput] = -sliders.back() * 0.1;
    for (std::size_t b = 0; b + 1 < N; ++b) {
        if (!sliders[b]) {
            continue;
        }
        eq.values[E::of(b, E::kShape)] = static_cast<double>(core::EqShape::Bell);
        eq.values[E::of(b, E::kFrequency)] = N == 4 ? tone[b] : centres[b];
        eq.values[E::of(b, E::kGain)] = -sliders[b] * 0.1;
    }
    chain.push_back(std::move(eq));
}

// A mix table's volume, balance, reverb or instrument (ADR-0208, ADR-0456): the
// value it sets at its beat and how many of the voice's beats it takes to get there (0 at
// once, as an instrument always is).
struct MixTableRead {
    std::size_t measure = 0;
    Fraction offset{};
    std::size_t voice = 0;
    core::MixParameter parameter = core::MixParameter::Volume;
    double value = 0.0;
    int beats = 0;
};

// A place in the song: a measure and whole notes into it.
struct Place {
    std::size_t measure = 0;
    Fraction offset{};

    friend bool operator==(const Place&, const Place&) = default;
    friend auto operator<=>(const Place&, const Place&) = default;
};

struct TrackData {
    std::string rseEffect{};
    int rseInstrument = -1;
    int rseBank = 0;
    std::array<int, 4> equalizer{};
    std::string name;
    std::optional<core::Colour> colour; // as Guitar Pro shows the track (ADR-0419)
    bool percussion = false;
    bool banjo = false;
    core::TrackMix mix;
    std::vector<int> strings; // open strings as MIDI numbers, string 1 (highest) first
    int capo = 0;
    int program = 0;
    std::vector<MixTableRead> mixTables; // volume and balance (ADR-0191, ADR-0194)
    detail::KeyIndex mixTableIndex;
    std::array<int, 4> effects{};
    std::array<std::vector<MixTableRead>, 4> modulation{};
    std::vector<Measure> measures;
    std::array<std::array<StringState, kStrings>, 2> voices{};
    long long pitchSum = 0;
    std::size_t noteCount = 0;
    int lowest = core::kMidiMax; // MIDI numbers of the track's notes
    int highest = 0;
};

struct HeaderData {
    TimeSignature time;
    KeySignature key;
    bool repeatStart = false;
    std::uint8_t repeatTimes = 0;
    std::uint8_t alternateEndings = 0;
    bool doubleBar = false;                      // ADR-0103
    TripletFeel tripletFeel = TripletFeel::None; // ADR-0104
    std::string section;                         // the marker's name (ADR-0062)
};

// ---- The reader ------------------------------------------------------------------

class BinaryReader {
public:
    BinaryReader(std::span<const std::uint8_t> bytes, Warnings& warnings,
                 const ImportBudget& budget)
        : in_(bytes), warnings_(warnings), budget_(budget, "Guitar Pro") {}

    Song read() {
        readVersion();
        readInfo();
        // Guitar Pro 3 and 4: triplet eighths for the whole song (ADR-0104).
        if (version_ < 500 && in_.flag()) {
            songFeel_ = TripletFeel::Eighth;
        }
        if (version_ >= 400) {
            readLyrics();
        }
        if (version_ >= 510) {
            in_.skip(4 + 4); // master volume and its companion
            // The master equalizer: ten bands and the gain, 0 for flat.
            for (auto& slider : masterEqualizer_) {
                slider = in_.i8();
            }
        }
        if (version_ >= 500) {
            in_.skip(7 * 4 + 2); // page size, margins, header and footer flags
            for (int i = 0; i < 10; ++i) {
                (void)in_.intByteString(); // header and footer templates
            }
            (void)in_.intByteString(); // tempo name
        }
        // The start tempo: a mix table at the very start replaces it.
        tempos_.push_back(core::ReadTempo{.bpm = static_cast<double>(in_.i32())});
        if (version_ >= 510) {
            in_.skip(1); // tempo hidden
        }
        // Guitar Pro 4 and 5 keep a byte for the key, then four more (octave).
        int key = 0;
        if (version_ >= 400) {
            key = in_.i8();
            in_.skip(4);
        } else {
            key = in_.i32();
        }
        readChannels();
        if (version_ >= 500) {
            readDirections();
            masterReverb_ = std::clamp(in_.i32(), 0, 100);
        }
        const std::size_t measureCount = in_.count(budget_.budget().maxMeasures, "measures");
        const std::size_t trackCount = in_.count(budget_.budget().maxTracks, "tracks");
        budget_.checkTrackStaffMeasures(trackCount, measureCount);
        readHeaders(measureCount, key);
        for (std::size_t t = 0; t < trackCount; ++t) {
            readTrack(t);
        }
        if (version_ >= 500) {
            in_.skip(version_ == 500 ? 2 : 1);
        }
        for (std::size_t m = 0; m < measureCount; ++m) {
            for (TrackData& track : tracks_) {
                readMeasure(track, m);
            }
        }
        return build();
    }

private:
    void readVersion() {
        // A 30-byte field; its text is checked before the padding is needed.
        constexpr std::size_t kField = 30;
        const std::size_t length = std::min<std::size_t>(in_.u8(), kField);
        const std::string text = in_.text(length);
        // "FICHIER GUITAR PRO v5.10": the version is the last four characters.
        const auto digit = [&text](std::size_t fromEnd) {
            const char c = text[text.size() - fromEnd];
            return c >= '0' && c <= '9' ? c - '0' : -1;
        };
        int major = -1;
        int minor = -1;
        if (text.size() >= 5 && text[text.size() - 5] == 'v' && text[text.size() - 3] == '.') {
            major = digit(4);
            if (digit(2) >= 0 && digit(1) >= 0) {
                minor = digit(2) * 10 + digit(1);
            }
        }
        if (major == 1 || major == 2) {
            throw FormatError{"Guitar Pro: Guitar Pro 1 and 2 files are not supported"};
        }
        if (major < 3 || major > 5 || minor < 0) {
            throw FormatError{std::format("Guitar Pro: unknown version \"{}\"", text)};
        }
        version_ = major * 100 + minor;
        in_.skip(kField - length);
    }

    void readInfo() {
        core::SongInfo& info = info_;
        info.title = trimmed(in_.intByteString());
        info.subtitle = trimmed(in_.intByteString());
        info.artist = trimmed(in_.intByteString());
        info.album = trimmed(in_.intByteString());
        info.words = trimmed(in_.intByteString());
        if (version_ >= 500) {
            info.music = trimmed(in_.intByteString());
        } else {
            info.music = info.words; // one "author" for words and music
        }
        info.copyright = trimmed(in_.intByteString());
        info.transcriber = trimmed(in_.intByteString());
        std::vector<std::string> notes;
        if (std::string instructions = trimmed(in_.intByteString()); !instructions.empty()) {
            notes.push_back(std::move(instructions));
        }
        const std::size_t lines = in_.count(budget_.budget().maxMeasures, "notice lines");
        for (std::size_t i = 0; i < lines; ++i) {
            if (std::string line = trimmed(in_.intByteString()); !line.empty()) {
                notes.push_back(std::move(line));
            }
        }
        for (const std::string& line : notes) {
            if (!info.notes.empty()) {
                info.notes += '\n';
            }
            info.notes += line;
        }
    }

    // Guitar Pro 4 and 5 keep the lyrics of one track: five lines, each from
    // its measure (1 for the first), placed when the track's beats are read
    // (ADR-0084).
    void readLyrics() {
        lyricsTrack_ = in_.i32();
        for (LyricsLine& line : lyrics_) {
            line.measure = in_.i32();
            line.text = in_.intString();
        }
    }

    void readChannels() {
        for (ChannelData& channel : channels_) {
            channel.program = in_.i32();
            channel.volume = in_.i8();
            channel.balance = in_.i8();
            for (int& effect : channel.effects) {
                effect = std::clamp<int>(in_.i8(), 0, 16);
            }
            in_.skip(2); // padding
        }
    }

    void readDirections() {
        // The measure (from 1) of each sign and jump, in GpDirection order, or -1.
        for (int& measure : directions_) {
            measure = in_.i16();
        }
    }

    void readHeaders(std::size_t count, int songKey) {
        TimeSignature time;
        KeySignature key;
        if (songKey >= -KeySignature::kMaxFifths && songKey <= KeySignature::kMaxFifths) {
            key = KeySignature(songKey, KeyMode::Major);
        }
        headers_.reserve(count);
        unsigned repeatTaken = 0;
        for (std::size_t m = 0; m < count; ++m) {
            if (version_ >= 500 && m > 0) {
                in_.skip(1);
            }
            const std::uint8_t flags = in_.u8();
            int numerator = time.numerator();
            int denominator = time.denominator();
            if ((flags & 0x01U) != 0) {
                numerator = in_.i8();
            }
            if ((flags & 0x02U) != 0) {
                denominator = in_.i8();
            }
            HeaderData header;
            header.repeatStart = (flags & 0x04U) != 0;
            header.doubleBar = (flags & 0x80U) != 0;
            header.tripletFeel = songFeel_;
            if (version_ < 500) {
                // Guitar Pro 3 and 4 count the times the section is played again,
                // and name one alternate ending: it takes every time up to its
                // number that no earlier ending of the repeat took.
                if ((flags & 0x08U) != 0) {
                    header.repeatTimes = repeatTimes(in_.u8() + 1);
                }
                if ((flags & 0x10U) != 0) {
                    header.alternateEndings =
                        endingUpTo(in_.u8(), header.repeatStart ? 0U : repeatTaken);
                }
                if (header.repeatStart) {
                    repeatTaken = 0;
                }
                repeatTaken |= static_cast<unsigned>(header.alternateEndings);
                if ((flags & 0x20U) != 0) {
                    header.section = readMarker();
                }
                if ((flags & 0x40U) != 0) {
                    key = readKey(key, m);
                }
            } else {
                // Guitar Pro 5 counts the times the section is played, and keeps
                // the alternate endings as bits (the first time in the lowest).
                if ((flags & 0x08U) != 0) {
                    header.repeatTimes = repeatTimes(in_.u8());
                }
                if ((flags & 0x20U) != 0) {
                    header.section = readMarker();
                }
                if ((flags & 0x40U) != 0) {
                    key = readKey(key, m);
                }
                if ((flags & 0x10U) != 0) {
                    header.alternateEndings = in_.u8();
                }
                if ((flags & 0x03U) != 0) {
                    in_.skip(4); // beaming
                }
                if ((flags & 0x10U) == 0) {
                    in_.skip(1);
                }
                // Triplet eighths or sixteenths (ADR-0104).
                switch (in_.u8()) {
                case 0:
                    break;
                case 1:
                    header.tripletFeel = TripletFeel::Eighth;
                    break;
                case 2:
                    header.tripletFeel = TripletFeel::Sixteenth;
                    break;
                default:
                    warnings_.add({}, "triplet feel dropped", m);
                }
            }
            if ((flags & 0x03U) != 0) {
                try {
                    time = TimeSignature(numerator, denominator);
                } catch (const std::invalid_argument&) {
                    warnings_.add({}, "unsupported time signatures replaced by the previous one",
                                  m);
                }
            }
            header.time = time;
            header.key = key;
            headers_.push_back(header);
        }
    }

    static std::uint8_t repeatTimes(int times) {
        return static_cast<std::uint8_t>(std::clamp(times, 2, 255));
    }

    // The times up to `number` that no earlier alternate ending of the current
    // repeat takes (Guitar Pro 3 and 4).
    [[nodiscard]] static std::uint8_t endingUpTo(int number, unsigned taken) {
        const unsigned upTo = (1U << std::clamp(number, 0, MeasureHeader::kMaxEnding)) - 1U;
        return static_cast<std::uint8_t>(upTo & ~taken);
    }

    // A marker names the section that starts at the measure (ADR-0062).
    std::string readMarker() {
        std::string name = trimmed(in_.intByteString());
        in_.skip(4); // colour
        return name;
    }

    KeySignature readKey(const KeySignature& previous, std::size_t m) {
        const int fifths = in_.i8();
        const KeyMode mode = in_.i8() == 1 ? KeyMode::Minor : KeyMode::Major;
        if (fifths < -KeySignature::kMaxFifths || fifths > KeySignature::kMaxFifths) {
            warnings_.add({}, "unsupported key signatures replaced by the previous one", m);
            return previous;
        }
        return KeySignature(fifths, mode);
    }

    void readTrack(std::size_t index) {
        if (version_ >= 500 && (index == 0 || version_ == 500)) {
            in_.skip(1);
        }
        const std::uint8_t flags = in_.u8();
        TrackData track;
        track.name = trimmed(in_.byteString(40));
        if (track.name.empty()) {
            track.name = std::format("Track {}", index + 1);
        }
        const std::int32_t stringCount = in_.i32();
        std::array<int, kStrings> tuning{};
        for (int& open : tuning) {
            open = in_.i32();
        }
        const int port = in_.i32();
        const int channel = in_.i32();
        in_.skip(4 + 4); // effect channel, fret count
        const int capo = in_.i32();
        const std::uint8_t red = in_.u8();
        const std::uint8_t green = in_.u8();
        const std::uint8_t blue = in_.u8();
        in_.skip(1);
        track.colour = core::Colour{.red = red, .green = green, .blue = blue};
        if (version_ >= 500) {
            // Display flags, sound settings and the RSE instrument.
            in_.skip(4 + 1 + 12 + 12);
            track.rseInstrument = in_.i32();
            in_.skip(4);
            track.rseBank = in_.i32();
            if (version_ == 500) {
                in_.skip(3);
            } else {
                in_.skip(4);
                for (auto& slider : track.equalizer) {
                    slider = in_.i8();
                }
                const auto effect = trimmed(in_.intByteString());
                const auto category = trimmed(in_.intByteString());
                if (effect.size() + category.size() < 255) {
                    track.rseEffect = trimmed(category + " " + effect);
                }
            }
        }
        track.percussion = (flags & 0x01U) != 0 || channel == 10;
        track.banjo = (flags & 0x04U) != 0;
        if (version_ >= 500) {
            track.mix.solo = (flags & 0x10U) != 0;
            track.mix.mute = (flags & 0x20U) != 0;
        }
        if (port >= 1 && port <= 4 && channel >= 1 && channel <= 16) {
            const auto slot = static_cast<std::size_t>((port - 1) * 16 + channel - 1);
            const ChannelData& data = channels_[slot];
            track.program = core::isMidi(data.program) ? data.program : 0;
            // Volume and balance count sixteenths; 8 is the centre.
            track.mix.volume = static_cast<double>(std::clamp(data.volume, 0, 16)) / 16.0;
            track.mix.pan = static_cast<double>(std::clamp(data.balance, 0, 16) - 8) / 8.0;
            track.effects = data.effects;
        }
        if (!track.percussion && stringCount >= 1 && stringCount <= kStrings) {
            const auto used = std::span(tuning).first(static_cast<std::size_t>(stringCount));
            if (std::ranges::all_of(used,
                                    [](int open) { return open > 0 && open <= core::kMidiMax; })) {
                track.strings.assign(used.begin(), used.end());
            }
        }
        if (capo >= 0 && capo <= Tuning::kMaxFret) {
            track.capo = capo;
        } else {
            warnings_.add(track.name, "capo outside the neck dropped");
        }
        tracks_.push_back(std::move(track));
    }

    void placeLyrics(Song& song) {
        if (std::ranges::all_of(
                lyrics_, [](const LyricsLine& line) { return trimmed(line.text).empty(); })) {
            return;
        }
        if (lyricsTrack_ < 1 || std::cmp_greater(lyricsTrack_, song.trackCount())) {
            warnings_.add({}, "lyrics of a missing track dropped");
            return;
        }
        core::Track& track = song.track(static_cast<std::size_t>(lyricsTrack_ - 1));
        std::size_t left = 0;
        for (std::size_t verse = 0; verse < lyrics_.size(); ++verse) {
            const LyricsLine& line = lyrics_[verse];
            left += core::placeVerse(track.staff(0), verse,
                                     static_cast<std::size_t>(std::max(line.measure, 1) - 1),
                                     line.text);
        }
        if (left > 0) {
            warnings_.add(track.name(), "lyrics after the last note dropped");
        }
    }

    void addDirections(Song& song) {
        for (std::size_t d = 0; d < directions_.size(); ++d) {
            const int measure = directions_[d];
            if (measure <= 0) {
                continue;
            }
            const auto m = static_cast<std::size_t>(measure - 1);
            if (m >= song.measureCount()) {
                warnings_.add({}, "signs and jumps past the last measure dropped");
            } else if (!detail::applyDirection(song.measureHeader(m),
                                               static_cast<detail::GpDirection>(d))) {
                warnings_.add({}, "two jumps in one measure: the last one kept", m);
            }
        }
    }

    void readMeasure(TrackData& track, std::size_t m) {
        Measure measure;
        const TimeSignature& time = headers_[m].time;
        const std::size_t voices = version_ >= 500 ? 2 : 1;
        for (std::size_t v = 0; v < voices; ++v) {
            Voice& voice = measure.voices[v];
            const std::size_t beats =
                in_.count(budget_.budget().maxBeatsPerVoice, "beats per voice");
            Fraction offset;
            for (std::size_t b = 0; b < beats; ++b) {
                readBeat(track, voice, v, m, offset);
            }
            const core::VoiceFill fill = core::voiceFill(voice, time);
            if (fill == core::VoiceFill::Incomplete && !voice.isEmpty()) {
                (void)core::fillWithRests(voice, time);
                warnings_.add(track.name, "short voices filled with rests", m);
            } else if (fill == core::VoiceFill::Overfull) {
                warnings_.add(track.name, "voices longer than their measure kept as written", m);
            }
        }
        // The line break; some writers leave it out at the end of the file,
        // after the last track's last measure, with nothing else missing.
        if (version_ >= 500 && !in_.atEnd()) {
            in_.skip(1);
        }
        track.measures.push_back(std::move(measure));
    }

    void readBeat(TrackData& track, Voice& voice, std::size_t v, std::size_t m, Fraction& offset) {
        budget_.addBeats(1);
        const std::uint8_t flags = in_.u8();
        std::uint8_t status = 1; // 0 empty (takes no time), 1 notes, 2 rest
        if ((flags & 0x40U) != 0) {
            status = in_.u8();
        }
        Beat beat{.duration = readDuration(flags, track.name, m)};
        if ((flags & 0x02U) != 0) {
            if (auto chord = readChord(track)) {
                beat.chord = chords_.share(std::move(*chord));
            }
        }
        if ((flags & 0x04U) != 0) { // text above the beat (ADR-0081)
            if (std::string text = in_.intByteString(); !text.empty()) {
                beat.text = core::SharedOptional(std::move(text));
            }
        }
        NoteDefaults defaults;
        if ((flags & 0x08U) != 0) {
            readBeatEffects(beat.effects, defaults);
        }
        if ((flags & 0x10U) != 0) {
            beat.effects.wah = readMixTable(track, offset, v, m);
        }
        // The beat before, in this measure or at the end of the previous one.
        const Beat* previous = nullptr;
        if (!voice.beats.empty()) {
            previous = &voice.beats.back();
        } else if (!track.measures.empty() && !track.measures.back().voices[v].beats.empty()) {
            previous = &track.measures.back().voices[v].beats.back();
        }
        const std::uint8_t strings = in_.u8();
        for (int s = 0; s < kStrings; ++s) {
            if ((strings & (1U << static_cast<unsigned>(kStrings - 1 - s))) != 0) {
                if (auto note = readNote(track, beat, previous, v, s + 1, defaults, m)) {
                    budget_.checkNotesPerBeat(beat.notes.size() + 1);
                    beat.notes.push_back(std::move(*note));
                }
            }
        }
        if (version_ >= 500) {
            const std::int16_t display = in_.i16();
            if ((static_cast<std::uint16_t>(display) & 0x0800U) != 0) {
                in_.skip(1); // secondary beam breaks
            }
        }
        if (status == 0) {
            return;
        }
        if (status == 2) {
            beat.notes.clear();
        }
        offset += beat.duration.length();
        voice.beats.push_back(std::move(beat));
    }

    Duration readDuration(std::uint8_t flags, const std::string& who, std::size_t m) {
        const std::size_t at = in_.position();
        const int code = in_.i8(); // -2 whole, -1 half, 0 quarter ... 4 sixty-fourth
        if (code < -2 || code > 5) {
            throw FormatError{
                std::format("Guitar Pro: damaged file: note value {} at byte {}", code, at)};
        }
        const auto value = static_cast<NoteValue>(static_cast<int>(NoteValue::Whole) + code + 2);
        Tuplet tuplet;
        if ((flags & 0x20U) != 0) {
            // "n in the time of" the power of two below n: 3:2, 5:4, 6:4, 7:4, 9:8...
            const std::int32_t actual = in_.i32();
            if (actual >= 3 && actual <= Tuplet::kMaxCount) {
                tuplet = Tuplet(
                    actual, static_cast<int>(std::bit_floor(static_cast<unsigned>(actual - 1))));
            } else if (actual > Tuplet::kMaxCount) {
                warnings_.add(who, "tuplets the model cannot hold written as plain notes", m);
            }
        }
        return Duration(value, (flags & 0x01U) != 0 ? 1 : 0, tuplet);
    }

    /// A beat's chord symbol (ADR-0080): its name and, when it has frets, a
    /// diagram over the track's strings. The chord's structure (root, kind,
    /// extensions), barres and fingerings are skipped.
    std::optional<ChordSymbol> readChord(const TrackData& track) {
        std::string name;
        std::int32_t firstFret = 0;
        std::array<std::int32_t, 7> frets{};
        frets.fill(ChordDiagram::kMuted);
        const auto readFrets = [&](std::size_t count) {
            firstFret = in_.i32();
            for (std::size_t i = 0; i < count; ++i) {
                frets.at(i) = in_.i32();
            }
        };
        if (version_ >= 500) {
            in_.skip(17); // format, sharp, root, kind, extension, bass, alteration, add
            name = in_.byteString(21);
            in_.skip(4);
            readFrets(7);
            in_.skip(32);
        } else if (const std::uint8_t format = in_.u8(); (format & 0x01U) == 0) {
            name = in_.intByteString();
            firstFret = in_.i32();
            if (firstFret != 0) { // six frets follow
                for (std::size_t i = 0; i < 6; ++i) {
                    frets.at(i) = in_.i32();
                }
            }
        } else if (version_ >= 400) {
            in_.skip(16);
            name = in_.byteString(22);
            in_.skip(3); // fifth, ninth, eleventh
            readFrets(7);
            in_.skip(32);
        } else {
            in_.skip(25);
            name = in_.byteString(22);
            in_.skip(12);
            readFrets(6);
            in_.skip(36);
        }
        ChordSymbol symbol{.name = trimmed(std::move(name)), .diagram = {}};
        const std::size_t strings = std::min(track.strings.size(), frets.size());
        const auto played = [](std::int32_t fret) {
            return fret >= 0 && fret <= Tuning::kMaxFret;
        };
        const auto on = frets | std::views::take(strings);
        if (!track.percussion && std::ranges::any_of(on, played)) {
            ChordDiagram diagram{
                .firstFret = static_cast<std::uint8_t>(std::clamp(firstFret, 1, Tuning::kMaxFret)),
                .frets = {}};
            for (const std::int32_t fret : on) {
                diagram.frets.push_back(played(fret) ? static_cast<std::int8_t>(fret)
                                                     : ChordDiagram::kMuted);
            }
            symbol.diagram = std::move(diagram);
        }
        if (symbol.name.empty() && !symbol.diagram) {
            return std::nullopt;
        }
        return symbol;
    }

    BendCurve readBend() {
        in_.skip(1 + 4); // type and the highest value
        const std::size_t count = in_.count(budget_.budget().maxBendPoints, "bend points");
        std::vector<BendPoint> points;
        for (std::size_t i = 0; i < count; ++i) {
            const std::int32_t position = in_.i32();
            const std::int32_t value = in_.i32();
            in_.skip(1); // vibrato
            const double rawPercent = static_cast<double>(position) * 100.0 / kBendPositions;
            const int percent = static_cast<int>(std::lround(std::clamp(rawPercent, 0.0, 100.0)));
            const int cents =
                2 * std::clamp(value, -BendCurve::kMaxCents / 2, BendCurve::kMaxCents / 2);
            if ((points.empty() || percent > points.back().position) &&
                points.size() < BendCurve::kMaxPoints) {
                points.push_back(BendPoint{.position = percent, .cents = cents});
            }
        }
        if (std::ranges::all_of(points, [](const BendPoint& point) { return point.cents == 0; })) {
            return {};
        }
        return BendCurve(std::move(points));
    }

    void readBeatEffects(core::BeatEffects& effects, NoteDefaults& defaults) {
        const std::uint8_t first = in_.u8();
        const std::uint8_t second = version_ >= 400 ? in_.u8() : std::uint8_t{0};
        if ((first & 0x01U) != 0) {
            defaults.vibrato = Vibrato::Slight;
        }
        if ((first & 0x02U) != 0) {
            defaults.vibrato = Vibrato::Wide;
        }
        if (version_ < 400 && (first & 0x04U) != 0) {
            defaults.harmonic = HarmonicKind::Natural;
        }
        if (version_ < 400 && (first & 0x08U) != 0) {
            defaults.harmonic = HarmonicKind::Artificial;
        }
        if ((first & 0x10U) != 0) {
            effects.fade = core::Fade::In;
        }
        if ((first & 0x20U) != 0) {
            // Tapping, slapping or popping; Guitar Pro 3 also keeps the whammy
            // bar here (kind 0) as one dip.
            const int kind = in_.u8();
            if (version_ < 400) {
                const std::int32_t value = in_.i32();
                if (kind == 0 && value != 0) {
                    const int cents =
                        -2 * std::clamp(value, -BendCurve::kMaxCents / 2, BendCurve::kMaxCents / 2);
                    effects.whammyBar = BendCurve({{.position = 0, .cents = 0},
                                                   {.position = 50, .cents = cents},
                                                   {.position = 100, .cents = 0}});
                }
            }
            effects.bassTechnique = kind == 1   ? core::BassTechnique::Tap
                                    : kind == 2 ? core::BassTechnique::Slap
                                    : kind == 3 ? core::BassTechnique::Pop
                                                : core::BassTechnique::None;
        }
        if ((second & 0x04U) != 0) {
            effects.whammyBar = readBend();
        }
        if ((first & 0x40U) != 0) {
            // How long the strum takes, from 1, a 128th note, to 6, a quarter:
            // upwards then downwards in version 5, the other way round before.
            int up = in_.i8();
            int down = in_.i8();
            if (version_ < 500) {
                std::swap(up, down);
            }
            effects.strum = up > 0     ? core::Strum::Up
                            : down > 0 ? core::Strum::Down
                                       : core::Strum::None;
            if (const int speed = up > 0 ? up : down; speed > 0) {
                effects.strumTiming.ticks = static_cast<std::uint16_t>(
                    core::StrumTiming::kMaxTicks >> (6 - std::clamp(speed, 1, 6)));
            }
        }
        if ((second & 0x01U) != 0) { // ADR-0478
            effects.strumStyle = core::StrumStyle::Rasgueado;
            if (effects.strum == core::Strum::None) {
                effects.strum = core::Strum::Down;
            }
        }
        if ((second & 0x02U) != 0) {
            const int pick = in_.i8();
            effects.pickStroke = pick == 1   ? core::PickStroke::Up
                                 : pick == 2 ? core::PickStroke::Down
                                             : core::PickStroke::None;
        }
    }

    // A beat's mix table: the instrument, volume, balance, effects and tempo
    // from there on, each -1 when it does not change, and how many beats each
    // change takes. Volume and balance count sixteenths, as the channel
    // table's do; they and the instrument are the track's mix changes
    // (ADR-0191, ADR-0208). Returns the wah pedal's mark, if the table moves it
    // (ADR-0429).
    core::Wah readMixTable(TrackData& track, const Fraction& offset, std::size_t v, std::size_t m) {
        core::Wah wah = core::Wah::None;
        const int instrument = in_.i8();
        if (version_ >= 500) {
            in_.skip(16); // RSE instrument
        }
        std::array<int, 6> values{}; // volume, balance, chorus, reverb, phaser, tremolo
        for (int& value : values) {
            value = in_.i8();
        }
        if (version_ >= 500) {
            (void)in_.intByteString(); // tempo name
        }
        const std::int32_t bpm = in_.i32();
        std::array<int, 6> transitions{}; // in beats
        for (std::size_t i = 0; i < values.size(); ++i) {
            if (values[i] >= 0) {
                transitions[i] = in_.i8();
            }
        }
        int transition = 0;
        if (bpm >= 0) {
            transition = in_.i8();
            if (version_ >= 510) {
                in_.skip(1); // tempo hidden
            }
        }
        for (std::size_t i = 0; i < track.effects.size(); ++i) {
            if (i == kReverbEffect || values[i + 2] < 0) {
                continue;
            }
            track.modulation[i].push_back({.measure = m,
                                           .offset = offset,
                                           .voice = v,
                                           .value = std::min(values[i + 2], 16) * 6.25,
                                           .beats = std::max(0, transitions[i + 2])});
        }
        if (version_ >= 400) {
            in_.skip(1); // which tracks the changes apply to
        }
        if (version_ >= 500) {
            // The wah opened (100) or closed (0); -1 leaves it, -2 turns it
            // off, which the model does not keep (ADR-0429). A position
            // between the two is the one it is nearer to.
            if (const int pedal = in_.i8(); pedal >= 0) {
                wah = pedal >= 50 ? core::Wah::Open : core::Wah::Closed;
            }
        }
        if (version_ >= 510) {
            (void)in_.intByteString(); // RSE effect
            (void)in_.intByteString(); // and its category
        }
        const auto change = [&](core::MixParameter parameter, double value, int beats) {
            const MixTableRead made{.measure = m,
                                    .offset = offset,
                                    .voice = v,
                                    .parameter = parameter,
                                    .value = value,
                                    .beats = std::max(beats, 0)};
            // One change of a parameter at a place: the last voice's.
            const std::size_t found = track.mixTableIndex.find(
                track.mixTables.size(), [&] { return detail::hashMixKey(m, offset, parameter); },
                [&](std::size_t i) {
                    const MixTableRead& c = track.mixTables[i];
                    return c.measure == m && c.offset == offset && c.parameter == parameter;
                });
            if (found != detail::KeyIndex::kNotFound) {
                track.mixTables[found] = made;
            } else {
                track.mixTables.push_back(made);
                track.mixTableIndex.record(track.mixTables.size(), [&](std::size_t i) {
                    const MixTableRead& c = track.mixTables[i];
                    return detail::hashMixKey(c.measure, c.offset, c.parameter);
                });
            }
        };
        if (values[0] >= 0) {
            change(core::MixParameter::Volume,
                   static_cast<double>(std::clamp(values[0], 0, 16)) / 16.0, transitions[0]);
        }
        if (values[1] >= 0) {
            change(core::MixParameter::Pan,
                   static_cast<double>(std::clamp(values[1], 0, 16) - 8) / 8.0, transitions[1]);
        }
        if (values[3] >= 0) {
            change(core::MixParameter::ReverbSend, detail::sendOf(std::min(values[3], 16), 16),
                   transitions[3]);
        }
        if (instrument >= 0) {
            change(core::MixParameter::Program,
                   static_cast<double>(std::min(instrument, core::kMidiMax)), 0);
        }
        if (bpm < 0) {
            return wah;
        }
        if (transition > 0) {
            warnings_.add({}, "gradual tempo changes written as sudden ones", m);
        }
        tempos_.push_back(
            core::ReadTempo{.measure = m, .offset = offset, .bpm = static_cast<double>(bpm)});
        return wah;
    }

    std::optional<Note> readNote(TrackData& track, Beat& beat, const Beat* previous, std::size_t v,
                                 int string, const NoteDefaults& defaults, std::size_t m) {
        budget_.addNotes(1);
        const std::uint8_t flags = in_.u8();
        std::uint8_t type = 1; // 1 normal, 2 tied, 3 dead
        if ((flags & 0x20U) != 0) {
            type = in_.u8();
        }
        if (version_ < 500 && (flags & 0x01U) != 0) {
            in_.skip(2); // a duration of its own
        }
        int dynamic = 6;
        if ((flags & 0x10U) != 0) {
            dynamic = in_.i8();
        }
        int fret = 0;
        if ((flags & 0x20U) != 0) {
            fret = in_.i8();
        }
        // The fingers of the fretting and the plucking hand (ADR-0093): -1 none,
        // 0 the thumb to 4 the little finger.
        Finger fingering = Finger::None;
        Finger pluck = Finger::None;
        if ((flags & 0x80U) != 0) {
            const auto finger = [](int value) {
                return value >= 0 && value <= 4 ? static_cast<Finger>(value + 1) : Finger::None;
            };
            fingering = finger(in_.i8());
            pluck = finger(in_.i8());
        }
        if (version_ >= 500) {
            if ((flags & 0x01U) != 0) {
                in_.skip(8); // a duration of its own
            }
            in_.skip(1);
        }
        core::NoteEffects effects;
        effects.fingering = fingering;
        effects.pluck = pluck;
        effects.dynamic = dynamicFor(dynamic);
        effects.ghost = (flags & 0x04U) != 0;
        if ((flags & 0x02U) != 0) {
            effects.accent = Accent::Marcato;
        } else if ((flags & 0x40U) != 0) {
            effects.accent = Accent::Accent;
        }
        effects.vibrato = defaults.vibrato;
        bool legatoToNext = false;
        std::optional<GraceRead> grace;
        if ((flags & 0x08U) != 0) {
            readNoteEffects(effects, beat.effects, legatoToNext, grace, fret, track.name, m);
        }
        if (defaults.harmonic == HarmonicKind::Natural) {
            effects.harmonic = {.kind = HarmonicKind::Natural,
                                .fretTenths =
                                    static_cast<std::int16_t>(std::clamp(fret, 0, 30) * 10)};
        } else if (defaults.harmonic == HarmonicKind::Artificial) {
            effects.harmonic = {.kind = HarmonicKind::Artificial, .fretTenths = 120};
        }

        StringState& state = track.voices[v][static_cast<std::size_t>(string - 1)];
        if (type == 2 && state.fret >= 0) {
            fret = state.fret; // a tie repeats the string's last fret
        } else if (type != 2 && state.legatoToNext) {
            effects.legatoFromPrevious = true;
        }
        effects.deadNote = type == 3;
        state.legatoToNext = legatoToNext;
        state.fret = fret;

        Note note;
        if (track.percussion) {
            if (!core::isMidi(fret)) {
                warnings_.add(track.name, "notes without a pitch dropped", m);
                return std::nullopt;
            }
            note = core::drumNoteOfKey(fret);
        } else {
            if (std::cmp_greater(string, track.strings.size()) || fret < 0 ||
                track.strings[static_cast<std::size_t>(string - 1)] + track.capo + fret >
                    core::kMidiMax) {
                warnings_.add(track.name, "notes without a pitch dropped", m);
                return std::nullopt;
            }
            const int midi =
                track.strings[static_cast<std::size_t>(string - 1)] + track.capo + fret;
            note.pitch = headers_[m].key.spell(midi);
            if (track.capo + fret <= Tuning::kMaxFret) {
                note.position = core::FretPosition{.string = static_cast<std::int8_t>(string),
                                                   .fret = static_cast<std::int8_t>(fret)};
            } else {
                warnings_.add(track.name, "frets beyond the 30th kept as pitches only", m);
            }
            track.pitchSum += midi;
            ++track.noteCount;
            track.lowest = std::min(track.lowest, midi);
            track.highest = std::max(track.highest, midi);
        }
        note.effects = effects;
        if (type == 2) {
            // Only a note just before on the same string can be held on.
            const bool held =
                previous != nullptr &&
                std::ranges::any_of(previous->notes, [&note, string](const Note& before) {
                    return before.pitch.midiNumber() == note.pitch.midiNumber() &&
                           (!before.position || before.position->string == string);
                });
            note.effects.tiedFromPrevious = held;
            if (!held) {
                warnings_.add(track.name, "ties after a rest played as new notes", m);
            }
        }
        if (grace) {
            addGrace(track, beat, note, string, *grace, m);
        }
        return note;
    }

    /// Puts a note's grace note on the note's string in the grace leading into
    /// its beat, one grace for all of the beat's grace notes (ADR-0079).
    void addGrace(const TrackData& track, Beat& beat, Note& note, int string, const GraceRead& read,
                  std::size_t m) {
        budget_.addNotes(1);
        const int fret = std::max(read.fret, 0);
        Note grace;
        if (track.percussion) {
            grace =
                core::drumNoteOfKey(fret <= core::kMidiMax ? fret : core::drumExchangeKey(note));
        }
        grace.effects.dynamic = dynamicFor(read.dynamic);
        grace.effects.deadNote = read.dead;
        if (!track.percussion) {
            const int midi =
                track.strings[static_cast<std::size_t>(string - 1)] + track.capo + fret;
            if (midi > core::kMidiMax) {
                warnings_.add(track.name, "notes without a pitch dropped", m);
                return;
            }
            grace.pitch = headers_[m].key.spell(midi);
            if (track.capo + fret <= Tuning::kMaxFret) {
                grace.position = core::FretPosition{.string = static_cast<std::int8_t>(string),
                                                    .fret = static_cast<std::int8_t>(fret)};
            }
        }
        switch (read.transition) {
        case 1:
            grace.effects.slideOut = SlideOut::Legato;
            break;
        case 2:
            warnings_.add(track.name, "bends from grace notes dropped", m);
            break;
        case 3:
            note.effects.legatoFromPrevious = true;
            break;
        default:
            break;
        }
        if (beat.graces.empty()) {
            budget_.checkGracesPerBeat(1);
            beat.graces.push_back(
                core::Grace{.duration = read.duration, .notes = {}, .onBeat = read.onBeat});
        }
        budget_.checkNotesPerBeat(beat.graces.front().notes.size() + 1);
        beat.graces.front().notes.push_back(std::move(grace));
    }

    GraceRead readGrace() {
        GraceRead grace;
        if (version_ >= 500) {
            grace.fret = in_.u8();
            grace.dynamic = in_.u8();
            grace.transition = in_.u8();
            grace.duration = graceDuration(in_.u8());
            const std::uint8_t flags = in_.u8();
            grace.dead = (flags & 0x01U) != 0;
            grace.onBeat = (flags & 0x02U) != 0;
        } else {
            // Guitar Pro 3-4: the duration comes before the transition, and a
            // dead grace note has fret -1.
            grace.fret = in_.i8();
            grace.dynamic = in_.u8();
            grace.duration = graceDuration(in_.u8());
            grace.transition = in_.i8();
            grace.dead = grace.fret < 0;
        }
        return grace;
    }

    void readNoteEffects(core::NoteEffects& effects, core::BeatEffects& beatEffects,
                         bool& legatoToNext, std::optional<GraceRead>& grace, int fret,
                         const std::string& who, std::size_t m) {
        const std::uint8_t first = in_.u8();
        const std::uint8_t second = version_ >= 400 ? in_.u8() : std::uint8_t{0};
        if ((first & 0x01U) != 0) {
            effects.bend = readBend();
        }
        legatoToNext = (first & 0x02U) != 0;
        if (version_ < 400 && (first & 0x04U) != 0) {
            effects.slideOut = SlideOut::Shift;
        }
        effects.letRing = (first & 0x08U) != 0;
        if ((first & 0x10U) != 0) {
            grace = readGrace();
        }
        if (version_ < 400) {
            return;
        }
        effects.staccato = (second & 0x01U) != 0;
        effects.palmMute = (second & 0x02U) != 0;
        if ((second & 0x04U) != 0) {
            if (const auto speed = tremoloSpeed(in_.i8())) {
                beatEffects.tremoloPicking = speed;
            } else {
                warnings_.add(who, "unknown tremolo picking speeds dropped", m);
            }
        }
        if ((second & 0x08U) != 0) {
            readSlide(effects);
        }
        if ((second & 0x10U) != 0) {
            readHarmonic(effects, fret, who, m);
        }
        if ((second & 0x20U) != 0) {
            // A trill to another fret of the string (ADR-0090): 1 sixteenths,
            // 2 thirty-seconds, 3 sixty-fourths.
            const int other = in_.i8();
            const std::uint8_t period = in_.u8();
            const int semitones = other - fret;
            if (fret >= 0 && semitones != 0 && core::Trill::inRange(semitones)) {
                effects.trill = core::Trill{.semitones = static_cast<std::int8_t>(semitones),
                                            .speed = period == 1   ? NoteValue::Sixteenth
                                                     : period == 3 ? NoteValue::SixtyFourth
                                                                   : NoteValue::ThirtySecond};
            } else {
                warnings_.add(who, "trills to an unusual note dropped", m);
            }
        }
        if ((second & 0x40U) != 0 && effects.vibrato == Vibrato::None) {
            effects.vibrato = Vibrato::Slight;
        }
    }

    void readSlide(core::NoteEffects& effects) {
        if (version_ < 500) {
            // One kind: -2 in from above, -1 in from below, 1 shift, 2 legato,
            // 3 out downwards, 4 out upwards.
            switch (in_.i8()) {
            case -2:
                effects.slideIn = SlideIn::FromAbove;
                break;
            case -1:
                effects.slideIn = SlideIn::FromBelow;
                break;
            case 1:
                effects.slideOut = SlideOut::Shift;
                break;
            case 2:
                effects.slideOut = SlideOut::Legato;
                break;
            case 3:
                effects.slideOut = SlideOut::Downwards;
                break;
            case 4:
                effects.slideOut = SlideOut::Upwards;
                break;
            default:
                break;
            }
            return;
        }
        // Flags, as in GPIF: 1 shift, 2 legato, 4 out downwards, 8 out upwards,
        // 16 in from below, 32 in from above.
        const std::uint8_t flags = in_.u8();
        if ((flags & 0x01U) != 0) {
            effects.slideOut = SlideOut::Shift;
        } else if ((flags & 0x02U) != 0) {
            effects.slideOut = SlideOut::Legato;
        } else if ((flags & 0x04U) != 0) {
            effects.slideOut = SlideOut::Downwards;
        } else if ((flags & 0x08U) != 0) {
            effects.slideOut = SlideOut::Upwards;
        }
        if ((flags & 0x10U) != 0) {
            effects.slideIn = SlideIn::FromBelow;
        } else if ((flags & 0x20U) != 0) {
            effects.slideIn = SlideIn::FromAbove;
        }
    }

    void readHarmonic(core::NoteEffects& effects, int fret, const std::string& who, std::size_t m) {
        const int kind = in_.i8();
        const auto tenths = [](int frets) {
            return static_cast<std::int16_t>(std::clamp(frets, 0, 30) * 10);
        };
        switch (kind) {
        case 1:
            effects.harmonic = {.kind = HarmonicKind::Natural, .fretTenths = tenths(fret)};
            return;
        case 2: // Guitar Pro 5: the harmonic's pitch follows
            in_.skip(3);
            effects.harmonic = {.kind = HarmonicKind::Artificial, .fretTenths = 120};
            return;
        case 3: {
            int above = 12;
            if (version_ >= 500) {
                const int tapped = in_.u8(); // the fret the right hand taps
                above = tapped > fret ? tapped - fret : 12;
            }
            effects.harmonic = {.kind = HarmonicKind::Tapped, .fretTenths = tenths(above)};
            return;
        }
        case 4:
            effects.harmonic = {.kind = HarmonicKind::Pinch, .fretTenths = 120};
            return;
        case 5:
            effects.harmonic = {.kind = HarmonicKind::Semi, .fretTenths = 120};
            return;
        case 15: // Guitar Pro 4: artificial harmonics 5, 7 and 12 frets above
        case 17:
        case 22:
            effects.harmonic = {.kind = HarmonicKind::Artificial,
                                .fretTenths = tenths(kind == 15   ? 5
                                                     : kind == 17 ? 7
                                                                  : 12)};
            return;
        default:
            warnings_.add(who, "unknown harmonics dropped", m);
            return;
        }
    }

    // ---- The song ------------------------------------------------------------------

    // Where a mix table that takes some beats gets to its value: the start of
    // the beat that many of its voice's beats after the table's own. One that
    // runs past the song's last beat gets there at the start of that beat.
    [[nodiscard]] Place endOfTransition(const TrackData& track, const MixTableRead& table,
                                        std::span<const std::size_t> nextNonEmpty) const {
        Place last{.measure = table.measure, .offset = table.offset};
        int left = table.beats;
        for (std::size_t m = table.measure; m < track.measures.size(); m = nextNonEmpty[m + 1]) {
            Fraction at{};
            for (const Beat& beat : track.measures[m].voices[table.voice].beats) {
                if (m == table.measure && at < table.offset) {
                    at += beat.duration.length();
                    continue;
                }
                if (left == 0) {
                    return {.measure = m, .offset = at};
                }
                last = {.measure = m, .offset = at};
                at += beat.duration.length();
                --left;
            }
            if (left == 0 && m + 1 < headers_.size()) {
                return {.measure = m + 1, .offset = Fraction{}};
            }
        }
        return last;
    }

    // A track's mix changes from its mix tables (ADR-0191). A table that takes
    // some beats moves the value in a straight line from what it was at the
    // table to its own, reached at the end of the transition (ADR-0194); cut
    // short by the parameter's next table, it moves on to that table's value.
    std::vector<core::MixChange> mixChangesOf(TrackData& track, const Song& song) {
        // A mix table past the end of an overfull measure has no place.
        std::erase_if(track.mixTables, [&](const MixTableRead& table) {
            return table.measure >= song.measureCount() ||
                   table.offset >= song.measureHeader(table.measure).timeSignature.measureLength();
        });
        std::ranges::stable_sort(track.mixTables, [](const MixTableRead& a, const MixTableRead& b) {
            return Place{.measure = a.measure, .offset = a.offset} <
                   Place{.measure = b.measure, .offset = b.offset};
        });
        std::array<std::vector<std::size_t>, 2> nextNonEmpty;
        const auto nextFor = [&](std::size_t voice) -> std::span<const std::size_t> {
            if (nextNonEmpty[voice].empty()) {
                const std::size_t count = track.measures.size();
                nextNonEmpty[voice].resize(count + 1, count);
                for (std::size_t m = count; m-- > 0;) {
                    nextNonEmpty[voice][m] = track.measures[m].voices[voice].beats.empty()
                                                 ? nextNonEmpty[voice][m + 1]
                                                 : m;
                }
            }
            return nextNonEmpty[voice];
        };
        std::vector<core::MixChange> changes = programChangesOf(track);
        for (const core::MixParameter parameter :
             {core::MixParameter::Volume, core::MixParameter::Pan,
              core::MixParameter::ReverbSend}) {
            std::vector<const MixTableRead*> tables;
            for (const MixTableRead& table : track.mixTables) {
                if (table.parameter == parameter) {
                    tables.push_back(&table);
                }
            }
            double current = parameter == core::MixParameter::Volume ? track.mix.volume
                             : parameter == core::MixParameter::Pan
                                 ? track.mix.pan
                                 : detail::sendOf(track.effects[kReverbEffect], 16);
            for (std::size_t i = 0; i < tables.size(); ++i) {
                const MixTableRead& table = *tables[i];
                const Place at{.measure = table.measure, .offset = table.offset};
                const core::MixChange sudden{.measure = table.measure,
                                             .offset = table.offset,
                                             .parameter = parameter,
                                             .value = table.value};
                const double from = current;
                current = table.value;
                if (table.beats == 0 || table.value == from) {
                    changes.push_back(sudden);
                    continue;
                }
                const Place end = endOfTransition(track, table, nextFor(table.voice));
                if (end == at) {
                    warnings_.add(
                        track.name,
                        parameter == core::MixParameter::ReverbSend
                            ? LossPhrase{"gradual send changes written as sudden ones"}
                            : LossPhrase{"gradual volume and pan changes written as sudden ones"},
                        table.measure);
                    changes.push_back(sudden);
                    continue;
                }
                core::MixChange start = sudden;
                start.value = from;
                start.gradual = true;
                changes.push_back(start);
                const bool cutShort =
                    i + 1 < tables.size() && end >= Place{.measure = tables[i + 1]->measure,
                                                          .offset = tables[i + 1]->offset};
                if (!cutShort) {
                    core::MixChange reached = sudden;
                    reached.measure = end.measure;
                    reached.offset = end.offset;
                    changes.push_back(reached);
                }
            }
        }
        return changes;
    }

    // A track's sound changes from its mix tables' instruments (ADR-0208), in
    // order of place, as written: core settles them (detail::settleMix()).
    static std::vector<core::MixChange> programChangesOf(const TrackData& track) {
        std::vector<core::MixChange> changes;
        for (const MixTableRead& table : track.mixTables) {
            if (table.parameter == core::MixParameter::Program) {
                changes.push_back({.measure = table.measure,
                                   .offset = table.offset,
                                   .parameter = core::MixParameter::Program,
                                   .value = table.value,
                                   .gradual = false});
            }
        }
        return changes;
    }

    Song build() {
        std::vector<core::Track> builtTracks;
        builtTracks.reserve(tracks_.size());
        std::size_t totalStaves = 0;
        for (TrackData& track : tracks_) {
            core::Track built = trackFor(track);
            budget_.checkStavesPerTrack(built.staffCount());
            totalStaves += built.staffCount();
            builtTracks.push_back(std::move(built));
        }
        budget_.checkTracks(builtTracks.size());
        budget_.checkTrackStaffMeasures(totalStaves, headers_.size());

        Song song;
        song.info() = std::move(info_);
        std::vector<std::optional<core::Colour>> colours;
        colours.reserve(tracks_.size());
        for (std::size_t t = 0; t < tracks_.size(); ++t) {
            core::Track& added = song.track(song.addTrack(std::move(builtTracks[t])));
            added.setMix(tracks_[t].mix);
            added.setSends({.reverb = detail::sendOf(tracks_[t].effects[kReverbEffect], 16)});
            colours.push_back(tracks_[t].colour);
        }
        detail::giveReadColours(song, colours);
        song.appendMeasures(headers_.size());
        for (std::size_t m = 0; m < headers_.size(); ++m) {
            MeasureHeader& header = song.measureHeader(m);
            header.timeSignature = headers_[m].time;
            header.keySignature = headers_[m].key;
            header.repeatStart = headers_[m].repeatStart;
            header.repeatTimes = headers_[m].repeatTimes;
            header.alternateEndings = headers_[m].alternateEndings;
            header.doubleBar = headers_[m].doubleBar;
            header.tripletFeel = headers_[m].tripletFeel;
            header.section = headers_[m].section;
        }
        addDirections(song);
        // The header's tempo and the mix tables', settled by core.
        detail::settleTempos(song, tempos_, warnings_);
        for (std::size_t t = 0; t < tracks_.size(); ++t) {
            TrackData& track = tracks_[t];
            core::Track& written = song.track(t);
            importEffects(song, t, track);
            // A volume or pan that repeats the one in force stays (ADR-0194).
            detail::settleMix(song, t, mixChangesOf(track, song), warnings_,
                              core::MixSettling{.keepRepeatedLevels = true});
            if (!written.staff(0).tuning().has_value()) {
                for (Measure& measure : track.measures) {
                    for (Voice& voice : measure.voices) {
                        for (Beat& beat : voice.beats) {
                            for (core::Grace& grace : beat.graces) {
                                for (Note& note : grace.notes) {
                                    note.position.reset();
                                }
                            }
                            for (Note& note : beat.notes) {
                                note.position.reset();
                            }
                        }
                    }
                }
            }
            if (written.staffCount() == 2) {
                writeGrandStaff(written, track.measures);
                continue;
            }
            for (std::size_t m = 0; m < track.measures.size(); ++m) {
                written.staff(0).measure(m) = std::move(track.measures[m]);
            }
        }
        placeLyrics(song);
        detail::addReverbForSends(song);
        std::vector<core::Effect> master;
        addEqualizer(master, masterEqualizer_);
        if (masterReverb_ > 0) {
            auto room = core::Effect::of(core::EffectKind::Reverb);
            room.values[core::ReverbParameter::kMix] = masterReverb_;
            master.push_back(std::move(room));
        }
        if (!master.empty()) {
            song.setEffects(core::ChainPlace::ofBus(core::Bus::Master), std::move(master));
        }
        return song;
    }

    void importEffects(Song& song, std::size_t trackIndex, TrackData& track) {
        using Kind = core::EffectKind;
        if (auto rig = detail::legacyRig(track.rseEffect)) {
            std::vector<core::Rig> rigs;
            rigs.push_back(std::move(*rig));
            song.setRigs(trackIndex, std::move(rigs));
        }
        std::vector<core::Effect> chain;
        addEqualizer(chain, track.equalizer);
        const auto add = [&](std::size_t slot, Kind kind, std::size_t parameter) {
            auto& tables = track.modulation[slot];
            if (track.effects[slot] <= 0 && tables.empty()) {
                return;
            }
            auto effect = core::Effect::of(kind);
            double current = track.effects[slot] * 6.25;
            effect.values[parameter] = current;
            std::ranges::stable_sort(tables, [](const auto& a, const auto& b) {
                return Place{a.measure, a.offset} < Place{b.measure, b.offset};
            });
            std::array<std::vector<std::size_t>, 2> next;
            for (const auto& table : tables) {
                const auto valid = [&](const Place& place) {
                    return place.measure < song.measureCount() &&
                           place.offset <
                               song.measureHeader(place.measure).timeSignature.measureLength();
                };
                const Place at{table.measure, table.offset};
                if (!valid(at)) {
                    continue;
                }
                auto& changes = effect.changes;
                while (!changes.empty() &&
                       Place{changes.back().measure, changes.back().offset} >= at) {
                    changes.pop_back();
                }
                if (table.beats > 0 && table.value != current) {
                    auto& lookup = next[table.voice];
                    if (lookup.empty()) {
                        const auto count = track.measures.size();
                        lookup.resize(count + 1, count);
                        for (std::size_t m = count; m-- > 0;) {
                            lookup[m] = track.measures[m].voices[table.voice].beats.empty()
                                            ? lookup[m + 1]
                                            : m;
                        }
                    }
                    const auto end = endOfTransition(track, table, lookup);
                    if (end > at && valid(end)) {
                        changes.push_back({at.measure, at.offset, parameter, current, true});
                        changes.push_back({end.measure, end.offset, parameter, table.value, false});
                        current = table.value;
                        continue;
                    }
                }
                current = table.value;
                changes.push_back({at.measure, at.offset, parameter, current, false});
            }
            chain.push_back(std::move(effect));
        };
        add(0, Kind::Chorus, core::ChorusParameter::kMix);
        add(2, Kind::Phaser, core::PhaserParameter::kMix);
        add(3, Kind::Tremolo, core::TremoloParameter::kDepth);
        if (!chain.empty()) {
            song.setEffects(core::ChainPlace::ofTrack(trackIndex), std::move(chain));
        }
    }

    // Whether a keyboard's notes reach below F3 and above G4, so that neither
    // clef holds them all without four ledger lines or more: such a keyboard
    // gets a grand staff (ADR-0075).
    static bool needsGrandStaff(const TrackData& track) {
        return track.noteCount > 0 && track.lowest < kLowestForTreble &&
               track.highest > kHighestForBass;
    }

    // The measures of a keyboard written on one staff, on the two staves of
    // its grand staff (ADR-0075): notes from middle C up on the upper staff,
    // the others on the lower one. A beat keeps its duration on both staves,
    // as a rest without its effects where a staff has none of its notes. A
    // voice without notes on a staff in a measure stays empty there, and the
    // voices a staff never has notes in are dropped, the others moving down to
    // fill from the first (the same in every measure, so ties keep their voice).
    static void writeGrandStaff(core::Track& track, std::vector<Measure>& measures) {
        std::array<std::vector<Measure>, 2> staves{std::vector<Measure>(measures.size()),
                                                   std::vector<Measure>(measures.size())};
        std::array<std::array<bool, Measure::kMaxVoices>, 2> used{};
        for (std::size_t m = 0; m < measures.size(); ++m) {
            for (std::size_t v = 0; v < Measure::kMaxVoices; ++v) {
                std::array<Voice, 2> parts{};
                std::array<bool, 2> sounding{};
                for (Beat& beat : measures[m].voices[v].beats) {
                    std::array<Beat, 2> halves{Beat{.duration = beat.duration},
                                               Beat{.duration = beat.duration}};
                    for (Note& note : beat.notes) {
                        halves[note.pitch.midiNumber() < kMiddleC ? 1 : 0].notes.push_back(
                            std::move(note));
                    }
                    for (std::size_t s = 0; s < 2; ++s) {
                        if (!halves[s].notes.empty()) {
                            halves[s].effects = beat.effects;
                            sounding[s] = true;
                        }
                        parts[s].beats.push_back(std::move(halves[s]));
                    }
                }
                for (std::size_t s = 0; s < 2; ++s) {
                    if (sounding[s]) {
                        staves[s][m].voices[v] = std::move(parts[s]);
                        used[s][v] = true;
                    }
                }
            }
        }
        for (std::size_t s = 0; s < 2; ++s) {
            std::array<std::size_t, Measure::kMaxVoices> to{};
            std::size_t next = 0;
            for (std::size_t v = 0; v < Measure::kMaxVoices; ++v) {
                if (used[s][v]) {
                    to[v] = next++;
                }
            }
            for (std::size_t m = 0; m < measures.size(); ++m) {
                Measure placed;
                for (std::size_t v = 0; v < Measure::kMaxVoices; ++v) {
                    if (used[s][v]) {
                        placed.voices[to[v]] = std::move(staves[s][m].voices[v]);
                    }
                }
                track.staff(s).measure(m) = std::move(placed);
            }
        }
    }

    static core::Track trackFor(const TrackData& track) {
        core::SharedOptional<core::GpSounds> sounds;
        if (track.rseInstrument >= 0 || track.rseBank > 0 || !track.rseEffect.empty()) {
            sounds = core::SharedOptional<core::GpSounds>(core::GpSounds{
                {track.program,
                 "GP5-" + std::to_string(track.rseInstrument) + "-" + std::to_string(track.rseBank),
                 track.rseEffect.empty() ? track.name : track.rseEffect}});
        }
        if (!sounds && !track.name.empty() && track.name.size() <= 256) {
            sounds = core::SharedOptional<core::GpSounds>(
                core::GpSounds{{track.program, {}, track.name}});
        }
        if (track.percussion) {
            return core::Track(track.name,
                               Instrument{.name = "Drums",
                                          .kind = InstrumentKind::Percussion,
                                          .midiProgram = 0,
                                          .writtenOffset = 0,
                                          .gpSounds = sounds},
                               {Staff(Clef::Percussion)});
        }
        InstrumentKind kind = detail::kindForProgram(track.program, false);
        if (track.banjo) {
            kind = InstrumentKind::Fretted;
        }
        const std::string name(core::generalMidiName(core::clampMidi(track.program)));
        if (kind == InstrumentKind::Fretted && !track.strings.empty()) {
            std::vector<Pitch> strings;
            for (const int open : track.strings) {
                strings.push_back(Pitch::fromMidi(open));
            }
            // Guitars and basses are written an octave above the sound.
            const Tuning tuning(strings);
            const bool bass = (track.program >= 32 && track.program <= 39) ||
                              core::frettedClef(tuning) == Clef::Bass8vb;
            return core::Track(track.name,
                               Instrument{.name = name,
                                          .kind = kind,
                                          .midiProgram = track.program,
                                          .writtenOffset = core::kSemitonesPerOctave,
                                          .gpSounds = sounds},
                               {Staff(bass ? Clef::Bass8vb : Clef::Treble8vb, tuning, track.capo)});
        }
        if (kind == InstrumentKind::Fretted) {
            kind = InstrumentKind::Pitched; // no tuning to place the notes with
        }
        if (kind == InstrumentKind::Keyboard && needsGrandStaff(track)) {
            return core::Track(track.name,
                               Instrument{.name = name,
                                          .kind = kind,
                                          .midiProgram = track.program,
                                          .writtenOffset = 0,
                                          .gpSounds = sounds},
                               {Staff(Clef::Treble), Staff(Clef::Bass)});
        }
        // Other instruments: the clef that suits the notes.
        const bool low =
            track.noteCount > 0 && track.pitchSum < 60LL * static_cast<long long>(track.noteCount);
        return core::Track(track.name,
                           Instrument{.name = name,
                                      .kind = kind,
                                      .midiProgram = track.program,
                                      .writtenOffset = 0,
                                      .gpSounds = sounds},
                           {Staff(low ? Clef::Bass : Clef::Treble)});
    }

    ByteReader in_;
    Warnings& warnings_;
    BudgetCounter budget_;
    int version_ = 0; // 300, 400, 406, 500, 510
    core::SongInfo info_;
    struct LyricsLine {
        std::int32_t measure = 1;
        std::string text{};
    };
    std::int32_t lyricsTrack_ = 0;
    std::array<LyricsLine, 5> lyrics_{};
    std::array<int, 11> masterEqualizer_{};
    int masterReverb_ = 0;
    std::array<ChannelData, 64> channels_{};              // four ports of sixteen MIDI channels
    std::array<int, detail::kGpDirections> directions_{}; // 0: none (Guitar Pro 3 and 4)
    std::vector<HeaderData> headers_;
    TripletFeel songFeel_ = TripletFeel::None; // Guitar Pro 3-4's, on every measure
    std::vector<TrackData> tracks_;
    std::vector<core::ReadTempo> tempos_; // in reading order, the start's first
    detail::ChordPool chords_;
};

} // namespace

ImportResult readGuitarProBinary(std::span<const std::uint8_t> bytes, const ImportBudget& budget) {
    Warnings warnings;
    ImportResult result;
    result.song = BinaryReader(bytes, warnings, budget).read();
    result.warnings = warnings.losses();
    return result;
}

} // namespace ghostnote::io::detail
