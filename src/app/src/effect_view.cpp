// SPDX-License-Identifier: AGPL-3.0-or-later
// How an effect's full view groups its parameters (ADR-0413).
#include "effect_view.hpp"

#include "mix_lane.hpp"
#include <QCoreApplication>
#include <QStringList>

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::app {

namespace {

struct MacroName {
    std::string_view key;
    const char* text;
};

constexpr std::array kMacroNames = {
    MacroName{"low", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Low")},
    MacroName{"middle", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Middle")},
    MacroName{"high", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "High")},
    MacroName{"air", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Air")},
    MacroName{"amount", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Amount")},
    MacroName{"speed", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Speed")},
    MacroName{"output", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Output")},
    MacroName{"mix", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Mix")},
    MacroName{"drive", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Drive")},
    MacroName{"tone", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Tone")},
    MacroName{"space", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Space")},
    MacroName{"decay", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Decay")},
    MacroName{"brightness", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Brightness")},
    MacroName{"time", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Time")},
    MacroName{"feedback", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Feedback")},
    MacroName{"ceiling", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Ceiling")},
    MacroName{"gain", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Gain")},
    MacroName{"release", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Release")},
    MacroName{"attack", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Attack")},
    MacroName{"sustain", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Sustain")},
    MacroName{"width", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Width")},
    MacroName{"lows-in-mono", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Lows in mono")},
    MacroName{"depth", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Depth")},
    MacroName{"mid", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Mid")},
    MacroName{"level", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Level")},
    MacroName{"rate", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Rate")},
    MacroName{"position", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Position")},
    MacroName{"starve", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Starve")},
    MacroName{"bass", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Bass")},
    MacroName{"treble", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Treble")},
    MacroName{"master", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Master")},
    MacroName{"balance", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Balance")},
    MacroName{"blend", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Blend")},
    MacroName{"crossover", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Crossover")},
    MacroName{"dry", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Dry")},
    MacroName{"first", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "First")},
    MacroName{"input", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Input")},
    MacroName{"level-1", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Level 1")},
    MacroName{"level-2", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Level 2")},
    MacroName{"level-3", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Level 3")},
    MacroName{"level-4", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Level 4")},
    MacroName{"mode", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Mode")},
    MacroName{"range", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Range")},
    MacroName{"second", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Second")},
    MacroName{"threshold", QT_TRANSLATE_NOOP("ghostnote::app::EffectMacro", "Threshold")},
};

QString sectionTitle(const char* text) {
    return QCoreApplication::translate("ghostnote::app::EffectView", text);
}

// A section of the view as the table below names it: a title (null for the
// main one), whether it is for the expert, and its parameters by name.
struct Named {
    const char* title = nullptr;
    bool expert = false;
    std::vector<std::string_view> names;
};

// The sections each kind shows before the groups it repeats and "More".
std::vector<Named> namedSections(core::EffectKind kind) {
    using K = core::EffectKind;
    switch (kind) {
    case K::Utility:
        return {{.title = nullptr, .expert = false, .names = {"gain", "width", "mono"}}};
    case K::Equalizer:
        return {{.title = nullptr, .expert = false, .names = {"output", "auto-gain", "warmth"}}};
    case K::Compressor:
        return {{.title = nullptr,
                 .expert = false,
                 .names = {"threshold", "ratio", "attack", "release", "makeup", "mix"}},
                {.title = QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "Shape"),
                 .expert = true,
                 .names = {"knee", "range", "character", "hold", "auto-release", "auto-makeup"}},
                {.title = QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "Side chain"),
                 .expert = true,
                 .names = {"link", "sidechain-hp", "lookahead", "oversample", "listen"}},
                {.title = QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "Colour"),
                 .expert = true,
                 .names = {"colour", "colour-drive", "colour-place", "colour-link"}}};
    case K::Saturation:
        return {{.title = nullptr,
                 .expert = false,
                 .names = {"drive", "style", "tone", "mix", "output"}}};
    case K::Reverb:
        return {
            {.title = nullptr,
             .expert = false,
             .names = {"type", "space", "decay", "pre-delay", "brightness", "mix"}},
            {.title = QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "Room"),
             .expert = true,
             .names = {"pre-delay-note", "distance", "width", "low-cut", "high-cut", "modulation"}},
            {.title = QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "Decay by frequency"),
             .expert = true,
             .names = {"low-decay", "high-decay", "low-crossover", "high-crossover"}}};
    case K::Delay:
        return {
            {.title = nullptr, .expert = false, .names = {"time", "time-note", "feedback", "mix"}}};
    case K::TransientShaper:
        return {
            {.title = nullptr, .expert = false, .names = {"attack", "sustain", "output", "mix"}}};
    case K::Limiter:
        return {{.title = nullptr, .expert = false, .names = {"gain", "ceiling", "release"}}};
    case K::Multiband:
        return {{.title = nullptr,
                 .expert = false,
                 .names = {"bands", "depth", "low-crossover", "high-crossover", "mix"}},
                {.title = QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "Low band"),
                 .expert = true,
                 .names = {"low-threshold", "low-ratio", "low-gain"}},
                {.title = QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "Middle band"),
                 .expert = true,
                 .names = {"mid-threshold", "mid-ratio", "mid-gain"}},
                {.title = QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "High band"),
                 .expert = true,
                 .names = {"high-threshold", "high-ratio", "high-gain"}},
                {.title = QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "Timing"),
                 .expert = true,
                 .names = {"attack", "release"}}};
    case K::Overdrive:
    case K::Distortion:
    case K::Fuzz:
        return {{.title = nullptr, .expert = false, .names = {"drive", "tone", "level", "starve"}}};
    case K::Cabinet:
        return {{.title = nullptr, .expert = false, .names = {"blend", "level"}}};
    case K::Capture:
        return {{.title = nullptr, .expert = false, .names = {"input", "level", "quality"}}};
    case K::Amp:
        return {{.title = nullptr,
                 .expert = false,
                 .names = {"gain", "bass", "middle", "treble", "master"}},
                {.title = QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "Voicing"),
                 .expert = true,
                 .names = {"voicing", "presence"}}};
    case K::Split:
        return {{.title = nullptr, .expert = false, .names = {"mode", "balance", "crossover"}}};
    case K::Mix:
        return {{.title = nullptr,
                 .expert = false,
                 .names = {"level-1", "pan-1", "level-2", "pan-2", "level-3", "pan-3", "level-4",
                           "pan-4"}}};
    case K::Chorus:
        return {{.title = nullptr, .expert = false, .names = {"rate", "rate-note", "depth", "mix"}},
                {.title = QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "Shape"),
                 .expert = true,
                 .names = {"delay", "width"}}};
    case K::Flanger:
        return {{.title = nullptr,
                 .expert = false,
                 .names = {"rate", "rate-note", "depth", "feedback", "mix"}},
                {.title = QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "Shape"),
                 .expert = true,
                 .names = {"delay", "width"}}};
    case K::Phaser:
        return {{.title = nullptr,
                 .expert = false,
                 .names = {"rate", "rate-note", "depth", "feedback", "mix"}},
                {.title = QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "Shape"),
                 .expert = true,
                 .names = {"stages", "vibe", "width"}}};
    case K::Volume:
        return {{.title = nullptr, .expert = false, .names = {"position", "taper"}}};
    case K::Octaver:
        return {{.title = nullptr,
                 .expert = false,
                 .names = {"dry", "first", "first-level", "second", "second-level"}}};
    case K::Whammy:
        return {{.title = nullptr,
                 .expert = false,
                 .names = {"position", "heel", "toe", "level", "dry"}}};
    case K::Rotary:
        return {{.title = nullptr,
                 .expert = false,
                 .names = {"speed", "slow", "fast", "ramp", "depth", "mix"}},
                {.title = QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "Speakers"),
                 .expert = true,
                 .names = {"crossover", "balance", "width"}}};
    case K::Wah:
        return {
            {.title = nullptr, .expert = false, .names = {"mode", "position", "resonance", "mix"}},
            {.title = QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "Sweep"),
             .expert = true,
             .names = {"low", "high", "lag"}},
            {.title = QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "Envelope"),
             .expert = true,
             .names = {"sensitivity", "attack", "release"}}};
    case K::Tremolo:
        return {
            {.title = nullptr, .expert = false, .names = {"rate", "rate-note", "depth", "shape"}},
            {.title = QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "Shape"),
             .expert = true,
             .names = {"width"}}};
    case K::Gate:
        return {
            {.title = nullptr,
             .expert = false,
             .names = {"mode", "threshold", "hysteresis", "attack", "hold", "release", "range"}}};
    }
    return {};
}

} // namespace

QString formatEffectMacroName(std::string_view name) {
    const auto found = std::ranges::find(kMacroNames, name, &MacroName::key);
    return found == kMacroNames.end()
               ? QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()))
               : QCoreApplication::translate("ghostnote::app::EffectMacro", found->text);
}

QString formatEffectPresetName(core::EffectKind kind, std::string_view name) {
    struct PresetName {
        core::EffectKind kind;
        std::string_view key;
        const char* text;
    };
    static constexpr std::array kPresetNames = {
        PresetName{core::EffectKind::Compressor, "pedal",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Compressor pedal")},
        PresetName{core::EffectKind::Overdrive, "blues",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Blues drive")},
        PresetName{core::EffectKind::Overdrive, "crunch",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Crunch drive")},
        PresetName{core::EffectKind::Overdrive, "boost",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Clean boost")},
        PresetName{core::EffectKind::Distortion, "classic",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Classic distortion")},
        PresetName{core::EffectKind::Distortion, "tight",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Tight distortion")},
        PresetName{core::EffectKind::Distortion, "wall",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Wall of sound")},
        PresetName{core::EffectKind::Fuzz, "vintage",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Vintage fuzz")},
        PresetName{core::EffectKind::Fuzz, "sputter",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Sputtering fuzz")},
        PresetName{core::EffectKind::Fuzz, "woolly",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Woolly fuzz")},
        PresetName{core::EffectKind::Amp, "sparkle",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Sparkling clean")},
        PresetName{core::EffectKind::Amp, "edge",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Edge of breakup")},
        PresetName{core::EffectKind::Amp, "roar",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Roaring crunch")},
        PresetName{core::EffectKind::Amp, "singing",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Singing lead")},
        PresetName{core::EffectKind::Amp, "modern",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Modern metal")},
        PresetName{core::EffectKind::Equalizer, "scoop",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Mid scoop")},
        PresetName{core::EffectKind::Equalizer, "presence",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Presence lift")},
        PresetName{core::EffectKind::Equalizer, "warm",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Warm")},
        PresetName{core::EffectKind::Equalizer, "tight",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Tight lows")},
        PresetName{core::EffectKind::Chorus, "classic",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Classic chorus")},
        PresetName{core::EffectKind::Chorus, "shimmer",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Shimmer")},
        PresetName{core::EffectKind::Chorus, "lush",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Lush chorus")},
        PresetName{core::EffectKind::Flanger, "jet",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Jet flanger")},
        PresetName{core::EffectKind::Flanger, "subtle",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Subtle flanger")},
        PresetName{core::EffectKind::Phaser, "classic",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Classic phaser")},
        PresetName{core::EffectKind::Phaser, "deep",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Deep phaser")},
        PresetName{core::EffectKind::Phaser, "vibe",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Univibe")},
        PresetName{core::EffectKind::Tremolo, "vintage",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Vintage tremolo")},
        PresetName{core::EffectKind::Tremolo, "choppy",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Choppy tremolo")},
        PresetName{core::EffectKind::Tremolo, "slow",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Slow swell")},
        PresetName{core::EffectKind::Rotary, "chorale",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Slow rotary")},
        PresetName{core::EffectKind::Rotary, "tremolo",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Fast rotary")},
        PresetName{core::EffectKind::Wah, "cry",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Cry wah")},
        PresetName{core::EffectKind::Wah, "funk",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Envelope funk")},
        PresetName{core::EffectKind::Wah, "vocal",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Vocal wah")},
        PresetName{core::EffectKind::Delay, "slapback",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Slapback")},
        PresetName{core::EffectKind::Delay, "eighths",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Dotted eighths")},
        PresetName{core::EffectKind::Delay, "ambient",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Ambient delay")},
        PresetName{core::EffectKind::Delay, "tape",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Tape echo")},
        PresetName{core::EffectKind::Reverb, "room",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Small room")},
        PresetName{core::EffectKind::Reverb, "plate",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Bright plate")},
        PresetName{core::EffectKind::Reverb, "hall",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Concert hall")},
        PresetName{core::EffectKind::Reverb, "ambience",
                   QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Ambience")},
    };
    for (const PresetName& known : kPresetNames) {
        if (known.kind == kind && known.key == name) {
            return QCoreApplication::translate("ghostnote::app::EffectPreset", known.text);
        }
    }
    return QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()));
}

namespace {

// The names of the preset files that come with Ghostnote (src/io/assets/presets),
// as the files write them: tests/app checks that every one is here.
constexpr std::array kPresetFileNames = {
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Gentle glue"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Even picking"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Steady bass"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Drum punch"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Warm tape"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Tube edge"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Gentle warmth"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Lo-fi crush"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Snappy attack"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Tighter tails"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "More room"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Transparent catch"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Loud master"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Headroom"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Even out"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Tame the lows"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Soften the highs"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Mono check"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Mono lows"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Wider"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Six decibels down"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Clean guitar polish"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Tight bass"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Lead in a space"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Master finish"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Acoustic up front"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Bass with bite"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Drums with punch"),
    QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Clear voice"),
};

// The tags of those files, and the one that makes a preset the player's
// default: tests/app checks that every one is here.
constexpr std::array kPresetTags = {
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "attack"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "bass"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "bite"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "bus"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "check"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "clean"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "crush"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "default"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "drums"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "gentle"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "guitar"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "harsh"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "highs"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "lead"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "level"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "lo-fi"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "loud"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "lows"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "master"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "mono"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "punch"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "room"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "safe"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "space"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "stereo"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "sustain"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "tape"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "tight"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "tube"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "voice"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "warm"),
    QT_TRANSLATE_NOOP("ghostnote::app::PresetTag", "wide"),
};

} // namespace

QString formatPresetTag(std::string_view tag) {
    if (knownPresetTag(tag)) {
        const std::string text(tag);
        return QCoreApplication::translate("ghostnote::app::PresetTag", text.c_str());
    }
    return QString::fromUtf8(tag.data(), static_cast<qsizetype>(tag.size()));
}

bool knownPresetTag(std::string_view tag) noexcept {
    return std::ranges::any_of(kPresetTags, [tag](const char* known) { return tag == known; });
}

QString formatPresetFileName(std::string_view name) {
    if (knownPresetFileName(name)) {
        const std::string text(name);
        return QCoreApplication::translate("ghostnote::app::EffectPreset", text.c_str());
    }
    return QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()));
}

QString formatPresetChainWords(const core::PresetFile& preset) {
    struct Words {
        std::string_view name;
        const char* text;
    };
    static constexpr std::array kWords{
        Words{"Clean guitar polish",
              QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset",
                                "Presence, even picking and a little warmth")},
        Words{"Tight bass",
              QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Firm lows and an even level")},
        Words{"Lead in a space",
              QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Compression, an echo and a room")},
        Words{"Master finish",
              QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Glue in bands and a ceiling")},
        Words{"Acoustic up front",
              QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "A clean body and a small room")},
        Words{"Bass with bite",
              QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset", "Compression and a little tube")},
        Words{"Drums with punch",
              QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset",
                                "More hit, and each part of the range in its place")},
        Words{"Clear voice", QT_TRANSLATE_NOOP("ghostnote::app::EffectPreset",
                                               "Without rumble, even and with air")},
    };
    const auto known = std::ranges::find(kWords, std::string_view(preset.name), &Words::name);
    if (known != kWords.end()) {
        return QCoreApplication::translate("ghostnote::app::EffectPreset", known->text);
    }
    QStringList effects;
    for (const core::Effect& effect : preset.effects) {
        effects.push_back(formatEffectName(effect.kind));
    }
    return effects.join(QStringLiteral(", "));
}

bool knownPresetFileName(std::string_view name) noexcept {
    return std::ranges::any_of(kPresetFileNames,
                               [name](const char* known) { return name == known; });
}

std::optional<QString> formatBuiltinRigText(std::string_view name) {
    // QT_TRANSLATE_NOOP takes a literal, so each is spelled out.
    struct RigText {
        std::string_view key;
        const char* text;
    };
    static constexpr std::array kTexts = {
        RigText{"Clean", QT_TRANSLATE_NOOP("ghostnote::app::BuiltinRig", "Clean")},
        RigText{"Crunch", QT_TRANSLATE_NOOP("ghostnote::app::BuiltinRig", "Crunch")},
        RigText{"Lead", QT_TRANSLATE_NOOP("ghostnote::app::BuiltinRig", "Lead")},
        RigText{"Metal", QT_TRANSLATE_NOOP("ghostnote::app::BuiltinRig", "Metal")},
        RigText{"Bass", QT_TRANSLATE_NOOP("ghostnote::app::BuiltinRig", "Bass")},
        RigText{"Acoustic", QT_TRANSLATE_NOOP("ghostnote::app::BuiltinRig", "Acoustic")},
        RigText{"Gain", QT_TRANSLATE_NOOP("ghostnote::app::BuiltinRig", "Gain")},
        RigText{"Tone", QT_TRANSLATE_NOOP("ghostnote::app::BuiltinRig", "Tone")},
        RigText{"Ambience", QT_TRANSLATE_NOOP("ghostnote::app::BuiltinRig", "Ambience")},
        RigText{"Level", QT_TRANSLATE_NOOP("ghostnote::app::BuiltinRig", "Level")},
        RigText{"Bright", QT_TRANSLATE_NOOP("ghostnote::app::BuiltinRig", "Bright")},
        RigText{"Warm", QT_TRANSLATE_NOOP("ghostnote::app::BuiltinRig", "Warm")},
        RigText{"Edge of breakup",
                QT_TRANSLATE_NOOP("ghostnote::app::BuiltinRig", "Edge of breakup")},
        RigText{"Rhythm", QT_TRANSLATE_NOOP("ghostnote::app::BuiltinRig", "Rhythm")},
        RigText{"Lead boost", QT_TRANSLATE_NOOP("ghostnote::app::BuiltinRig", "Lead boost")},
        RigText{"Chug", QT_TRANSLATE_NOOP("ghostnote::app::BuiltinRig", "Chug")},
        RigText{"Solo", QT_TRANSLATE_NOOP("ghostnote::app::BuiltinRig", "Solo")},
        RigText{"Fingers", QT_TRANSLATE_NOOP("ghostnote::app::BuiltinRig", "Fingers")},
        RigText{"Grit", QT_TRANSLATE_NOOP("ghostnote::app::BuiltinRig", "Grit")},
        RigText{"Strummed", QT_TRANSLATE_NOOP("ghostnote::app::BuiltinRig", "Strummed")},
        RigText{"Fingerpicked", QT_TRANSLATE_NOOP("ghostnote::app::BuiltinRig", "Fingerpicked")},
    };
    for (const RigText& known : kTexts) {
        if (known.key == name) {
            return QCoreApplication::translate("ghostnote::app::BuiltinRig", known.text);
        }
    }
    return std::nullopt;
}

QString shownRigText(std::string_view name) {
    return formatBuiltinRigText(name).value_or(
        QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size())));
}

std::vector<EffectSection> effectSections(core::EffectKind kind) {
    const std::span<const core::EffectParameter> parameters = core::effectParameters(kind);
    std::vector<bool> placed(parameters.size(), false);
    std::vector<EffectSection> sections;
    const auto take = [&](EffectSection section) {
        if (!section.parameters.empty()) {
            sections.push_back(std::move(section));
        }
    };
    for (const Named& named : namedSections(kind)) {
        EffectSection section{.title =
                                  named.title != nullptr ? sectionTitle(named.title) : QString(),
                              .expert = named.expert,
                              .group = -1,
                              .parameters = {}};
        for (const std::string_view name : named.names) {
            const std::optional<std::size_t> place = core::parameterIndex(kind, name);
            if (place && !placed[*place]) {
                placed[*place] = true;
                section.parameters.push_back(*place);
            }
        }
        take(std::move(section));
    }
    // The groups it repeats, each its own section.
    const core::RepeatedParameters repeated = core::repeatedParameters(kind);
    for (std::size_t g = 0; g < repeated.count; ++g) {
        EffectSection section{
            .title =
                repeated.prefix == "band"
                    ? sectionTitle(QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "Band %1"))
                          .arg(static_cast<int>(g + 1))
                    : QStringLiteral("%1 %2")
                          .arg(QString::fromUtf8(repeated.prefix.data(),
                                                 static_cast<qsizetype>(repeated.prefix.size())))
                          .arg(static_cast<int>(g + 1)),
            .expert = true,
            .group = static_cast<int>(g),
            .parameters = {}};
        const std::size_t first = repeated.first + (g * repeated.size);
        for (std::size_t p = first; p < first + repeated.size && p < parameters.size(); ++p) {
            if (!placed[p]) {
                placed[p] = true;
                section.parameters.push_back(p);
            }
        }
        take(std::move(section));
    }
    EffectSection more{.title =
                           sectionTitle(QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "More")),
                       .expert = true,
                       .group = -1,
                       .parameters = {}};
    for (std::size_t p = 0; p < parameters.size(); ++p) {
        if (!placed[p]) {
            more.parameters.push_back(p);
        }
    }
    // A kind with no main parameters named shows its first ones as its main.
    if (sections.empty() || !sections.front().title.isEmpty()) {
        more.title.clear();
        more.expert = false;
        sections.insert(sections.begin(), std::move(more));
    } else {
        take(std::move(more));
    }
    return sections;
}

} // namespace ghostnote::app
