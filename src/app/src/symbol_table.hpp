// SPDX-License-Identifier: AGPL-3.0-or-later
// The tables of the symbol catalogue: what every symbol is called and does,
// the words it is found by, and where each player finds it. Read by
// symbol_catalogue.cpp only.
//
// A sign is drawn from its first letter: "g:" a glyph of the music font by its
// code point, "i:" an icon of Icons.qml, "p:" a path on a 24 x 24 grid, "l:"
// bold letters, "t:" plain ones, "e:" italic ones, "b:" boxed ones, "v:" the
// number of an ending under its bracket, "d:" a chord diagram.
//
// A row of the view that shows every sign at once lists symbols by name: "|"
// parts two of them with a short bar, "!" starts another group in the same
// row, "/" starts a group in a row of its own; "bend$" are the amounts of a
// symbol and "jump>" one sign that opens its forms.
#pragma once

#include "symbol_catalogue.hpp"
#include <QtGlobal>
#include <QtTranslation>

#include <array>

namespace ghostnote::app {

struct Called {
    SymbolPlayer player;
    Symbol symbol;
    const char* name;
    std::span<const SymbolForm> forms;
};

constexpr std::array kTieForms{
    SymbolForm{
        "on", QT_TRANSLATE_NOOP("EffectsPalette", "Tie"),
        QT_TRANSLATE_NOOP("EffectsPalette", "Lengthens the note before: it is not played again."),
        QT_TRANSLATE_NOOP("EffectsPalette", "hold join sustain lengthen"), "i:tie"},
};
constexpr std::array kLegatoForms{
    SymbolForm{
        "on", QT_TRANSLATE_NOOP("EffectsPalette", "Hammer-on or pull-off"),
        QT_TRANSLATE_NOOP("EffectsPalette",
                          "Only the first note is picked: the fretting hand sounds the second."),
        QT_TRANSLATE_NOOP("EffectsPalette", "hammer pull legato slur h p"), "l:H/P"},
};
constexpr std::array kSlideForms{
    SymbolForm{"shift", QT_TRANSLATE_NOOP("EffectsPalette", "Shift slide"),
               QT_TRANSLATE_NOOP("EffectsPalette",
                                 "The finger slides and the note it reaches is picked again."),
               QT_TRANSLATE_NOOP("EffectsPalette", "glissando gliss drag"), "i:slide"},
    SymbolForm{"legato", QT_TRANSLATE_NOOP("EffectsPalette", "Legato slide"),
               QT_TRANSLATE_NOOP("EffectsPalette",
                                 "The finger slides and the note it reaches is not picked."),
               QT_TRANSLATE_NOOP("EffectsPalette", "glissando gliss drag slur"), "i:slideLegato"},
};
constexpr std::array kSlideInForms{
    SymbolForm{"below", QT_TRANSLATE_NOOP("EffectsPalette", "Slide in from below"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Reaches the note sliding from a lower fret."),
               QT_TRANSLATE_NOOP("EffectsPalette", "scoop enter gliss"), "i:slideInBelow"},
    SymbolForm{"above", QT_TRANSLATE_NOOP("EffectsPalette", "Slide in from above"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Reaches the note sliding from a higher fret."),
               QT_TRANSLATE_NOOP("EffectsPalette", "enter gliss plop"), "i:slideInAbove"},
};
constexpr std::array kSlideOutForms{
    SymbolForm{"down", QT_TRANSLATE_NOOP("EffectsPalette", "Slide out downwards"),
               QT_TRANSLATE_NOOP("EffectsPalette",
                                 "The note is played and the finger falls towards the low frets."),
               QT_TRANSLATE_NOOP("EffectsPalette", "fall drop leave gliss"), "i:slideOutDown"},
    SymbolForm{
        "up", QT_TRANSLATE_NOOP("EffectsPalette", "Slide out upwards"),
        QT_TRANSLATE_NOOP("EffectsPalette", "The note is played and the finger runs up the neck."),
        QT_TRANSLATE_NOOP("EffectsPalette", "doit leave gliss"), "i:slideOutUp"},
};
constexpr std::array kSlurForms{
    SymbolForm{
        "on", QT_TRANSLATE_NOOP("EffectsPalette", "Slur"),
        QT_TRANSLATE_NOOP("EffectsPalette", "Joins the notes into one phrase, with no gaps."),
        QT_TRANSLATE_NOOP("EffectsPalette", "phrase phrasing legato"), "i:slur"},
};
constexpr std::array kBendForms{
    SymbolForm{"bend", QT_TRANSLATE_NOOP("EffectsPalette", "Bend"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The string is pushed and the note goes up."),
               QT_TRANSLATE_NOOP("EffectsPalette", "push stretch string up"), "i:bend"},
    SymbolForm{"release", QT_TRANSLATE_NOOP("EffectsPalette", "Bend and release"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Goes up and comes back to where it started."),
               QT_TRANSLATE_NOOP("EffectsPalette", "push stretch back"), "i:bendRelease"},
    SymbolForm{"prebend", QT_TRANSLATE_NOOP("EffectsPalette", "Pre-bend"),
               QT_TRANSLATE_NOOP("EffectsPalette",
                                 "The string is pushed before it is picked: the note starts high."),
               QT_TRANSLATE_NOOP("EffectsPalette", "push stretch before"), "i:prebend"},
    SymbolForm{
        "prebend-release", QT_TRANSLATE_NOOP("EffectsPalette", "Pre-bend and release"),
        QT_TRANSLATE_NOOP("EffectsPalette", "Starts high and comes down as the string is let go."),
        QT_TRANSLATE_NOOP("EffectsPalette", "push stretch before back"), "i:prebendRelease"},
    SymbolForm{
        "custom", QT_TRANSLATE_NOOP("EffectsPalette", "Bend of your own"),
        QT_TRANSLATE_NOOP("EffectsPalette", "Goes up and down as you draw it."),
        QT_TRANSLATE_NOOP("EffectsPalette", "curve custom draw points double"),
        "p:M2 20q4 0 4-14M3.5 8.5L6 5l2.5 3.5M9 6q3 1 3 12M12 18q5 0 5-12M14.5 8.5L17 5l2.5 3.5"},
};
constexpr std::array kVibratoForms{
    SymbolForm{"slight", QT_TRANSLATE_NOOP("EffectsPalette", "Slight vibrato"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The note wavers a little."),
               QT_TRANSLATE_NOOP("EffectsPalette", "shake waver"), "i:vibrato"},
    SymbolForm{
        "wide", QT_TRANSLATE_NOOP("EffectsPalette", "Wide vibrato"),
        QT_TRANSLATE_NOOP("EffectsPalette", "The note wavers a lot: the string moves further."),
        QT_TRANSLATE_NOOP("EffectsPalette", "shake waver strong"), "i:vibratoWide"},
};
constexpr std::array kWhammyForms{
    SymbolForm{
        "dive", QT_TRANSLATE_NOOP("EffectsPalette", "Dive"),
        QT_TRANSLATE_NOOP("EffectsPalette", "The bar takes the note down and leaves it there."),
        QT_TRANSLATE_NOOP("EffectsPalette", "tremolo arm bar whammy down"), "i:whammyDive"},
    SymbolForm{"dip", QT_TRANSLATE_NOOP("EffectsPalette", "Dip"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Goes down for a moment and comes back."),
               QT_TRANSLATE_NOOP("EffectsPalette", "tremolo arm bar whammy back"), "i:whammyDip"},
    SymbolForm{
        "predive", QT_TRANSLATE_NOOP("EffectsPalette", "Pre-dive"),
        QT_TRANSLATE_NOOP("EffectsPalette", "The bar is pushed before the note: it starts low."),
        QT_TRANSLATE_NOOP("EffectsPalette", "tremolo arm bar whammy before"), "i:whammyPredive"},
    SymbolForm{"predive-return", QT_TRANSLATE_NOOP("EffectsPalette", "Pre-dive and return"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Starts low and comes up to its place."),
               QT_TRANSLATE_NOOP("EffectsPalette", "tremolo arm bar whammy before up"),
               "i:whammyPrediveRelease"},
    SymbolForm{"vibrato-slight", QT_TRANSLATE_NOOP("EffectsPalette", "Slight whammy bar vibrato"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The bar wavers the note a little."),
               QT_TRANSLATE_NOOP("EffectsPalette", "tremolo arm bar whammy shake waver"),
               "p:M2 6h4M4 6v4M2 15q2.5-2.5 5 0t5 0 5 0 5 0"},
    SymbolForm{
        "vibrato", QT_TRANSLATE_NOOP("EffectsPalette", "Whammy bar vibrato"),
        QT_TRANSLATE_NOOP("EffectsPalette", "The bar goes up and down while the note sounds."),
        QT_TRANSLATE_NOOP("EffectsPalette", "tremolo arm bar whammy shake waver"),
        "p:M2 6h4M4 6v4M2 15q2.5-5 5 0t5 0 5 0 5 0"},
    SymbolForm{"custom", QT_TRANSLATE_NOOP("EffectsPalette", "Whammy bar of your own"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Goes down and back as you draw it."),
               QT_TRANSLATE_NOOP("EffectsPalette", "tremolo arm bar whammy curve custom draw"),
               "p:M2 6h3l4 11 4-11 4 11h5"},
};
constexpr std::array kPalmMuteForms{
    SymbolForm{
        "on", QT_TRANSLATE_NOOP("EffectsPalette", "Palm mute"),
        QT_TRANSLATE_NOOP("EffectsPalette", "The palm rests by the bridge: short and muffled."),
        QT_TRANSLATE_NOOP("EffectsPalette", "pm muffled damp chug"), "l:P.M."},
    SymbolForm{"75", QT_TRANSLATE_NOOP("EffectsPalette", "Palm mute 75 %"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The palm presses less: it rings a little."),
               QT_TRANSLATE_NOOP("EffectsPalette", "pm muffled half light chug"), "l:75"},
    SymbolForm{"50", QT_TRANSLATE_NOOP("EffectsPalette", "Palm mute 50 %"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Half of the palm: between muffled and open."),
               QT_TRANSLATE_NOOP("EffectsPalette", "pm muffled half light chug"), "l:50"},
    SymbolForm{"25", QT_TRANSLATE_NOOP("EffectsPalette", "Palm mute 25 %"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The palm hardly touches: nearly open."),
               QT_TRANSLATE_NOOP("EffectsPalette", "pm muffled half light chug"), "l:25"},
    SymbolForm{
        "opening", QT_TRANSLATE_NOOP("EffectsPalette", "Palm mute that opens"),
        QT_TRANSLATE_NOOP("EffectsPalette",
                          "Over the notes chosen: all of the palm on the first, none on the last."),
        QT_TRANSLATE_NOOP("EffectsPalette", "pm gradual lift release chug"), "p:M3 5v14l18-1"},
    SymbolForm{
        "closing", QT_TRANSLATE_NOOP("EffectsPalette", "Palm mute that closes"),
        QT_TRANSLATE_NOOP("EffectsPalette",
                          "Over the notes chosen: none of the palm on the first, all on the last."),
        QT_TRANSLATE_NOOP("EffectsPalette", "pm gradual press chug"), "p:M21 5v14l-18-1"},
};
constexpr std::array kDeadNoteForms{
    SymbolForm{
        "on", QT_TRANSLATE_NOOP("EffectsPalette", "Dead note"),
        QT_TRANSLATE_NOOP("EffectsPalette", "A dry hit with no pitch: the hand damps the string."),
        QT_TRANSLATE_NOOP("EffectsPalette", "mute muted x scratch percussive"), "i:deadNote"},
};
constexpr std::array kLetRingForms{
    SymbolForm{
        "on", QT_TRANSLATE_NOOP("EffectsPalette", "Let ring"),
        QT_TRANSLATE_NOOP("EffectsPalette", "The string keeps sounding over the next notes."),
        QT_TRANSLATE_NOOP("EffectsPalette", "sustain open arpeggio"), "i:letRing"},
};
constexpr std::array kGhostForms{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Ghost note"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Played very softly: it is hardly heard."),
               QT_TRANSLATE_NOOP("EffectsPalette", "soft weak parentheses brackets"),
               "i:ghostNote"},
};
constexpr std::array kHarmonicForms{
    SymbolForm{"natural", QT_TRANSLATE_NOOP("EffectsPalette", "Natural harmonic"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The string is touched right over the fret."),
               QT_TRANSLATE_NOOP("EffectsPalette", "nh bell touch"), "l:N.H."},
    SymbolForm{"artificial", QT_TRANSLATE_NOOP("EffectsPalette", "Artificial harmonic"),
               QT_TRANSLATE_NOOP("EffectsPalette",
                                 "A fret is held and the string touched twelve frets above."),
               QT_TRANSLATE_NOOP("EffectsPalette", "ah touch"), "l:A.H."},
    SymbolForm{
        "pinch", QT_TRANSLATE_NOOP("EffectsPalette", "Pinch harmonic"),
        QT_TRANSLATE_NOOP("EffectsPalette", "The pick and the thumb brush the string: it squeals."),
        QT_TRANSLATE_NOOP("EffectsPalette", "ph squeal"), "l:P.H."},
    SymbolForm{"tapped", QT_TRANSLATE_NOOP("EffectsPalette", "Tapped harmonic"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The string is tapped twelve frets above."),
               QT_TRANSLATE_NOOP("EffectsPalette", "th tap"), "l:T.H."},
    SymbolForm{"semi", QT_TRANSLATE_NOOP("EffectsPalette", "Semi-harmonic"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The note and its harmonic sound together."),
               QT_TRANSLATE_NOOP("EffectsPalette", "sh"), "l:S.H."},
};
constexpr std::array kWahForms{
    SymbolForm{"open", QT_TRANSLATE_NOOP("EffectsPalette", "Wah open"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Toe down: a bright sound."),
               QT_TRANSLATE_NOOP("EffectsPalette", "pedal o toe bright"), "l:o"},
    SymbolForm{"closed", QT_TRANSLATE_NOOP("EffectsPalette", "Wah closed"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Heel down: a dark sound."),
               QT_TRANSLATE_NOOP("EffectsPalette", "pedal + heel dark"), "l:+"},
};
constexpr std::array kAccentForms{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Accent"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Louder than the notes around it."),
               QT_TRANSLATE_NOOP("EffectsPalette", "loud stress stand out >"), "g:E4A0"},
};
constexpr std::array kMarcatoForms{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Marcato"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Louder still, and a little shorter."),
               QT_TRANSLATE_NOOP("EffectsPalette", "loud strong heavy accent ^"), "g:E4AC"},
};
constexpr std::array kStaccatoForms{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Staccato"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Short: it lasts about half."),
               QT_TRANSLATE_NOOP("EffectsPalette", "short dot detached"), "g:E4A2"},
};
constexpr std::array kStaccatissimoForms{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Staccatissimo"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Very short, like a peck."),
               QT_TRANSLATE_NOOP("EffectsPalette", "short wedge"), "g:E4A6"},
};
constexpr std::array kTenutoForms{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Tenuto"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Held for all it lasts."),
               QT_TRANSLATE_NOOP("EffectsPalette", "hold long line"), "g:E4A4"},
};
constexpr std::array kFermataForms{
    SymbolForm{"short", QT_TRANSLATE_NOOP("EffectsPalette", "Short fermata"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Holds the note a little longer than written."),
               QT_TRANSLATE_NOOP("EffectsPalette", "pause hold stop"), "g:E4C4"},
    SymbolForm{"normal", QT_TRANSLATE_NOOP("EffectsPalette", "Fermata"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Holds the note as long as you like."),
               QT_TRANSLATE_NOOP("EffectsPalette", "pause hold stop"), "g:E4C0"},
    SymbolForm{"long", QT_TRANSLATE_NOOP("EffectsPalette", "Long fermata"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Holds the note much longer than written."),
               QT_TRANSLATE_NOOP("EffectsPalette", "pause hold stop"), "g:E4C6"},
};
constexpr std::array kBreathForms{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Breath mark"),
               QT_TRANSLATE_NOOP("EffectsPalette", "A short breath before going on."),
               QT_TRANSLATE_NOOP("EffectsPalette", "comma breathe rest"), "g:E4CE"},
};
constexpr std::array kCaesuraForms{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Caesura"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The music stops for a moment before going on."),
               QT_TRANSLATE_NOOP("EffectsPalette", "cut stop silence //"), "g:E4D1"},
};
constexpr std::array kDynamicForms{
    SymbolForm{"ppp", QT_TRANSLATE_NOOP("EffectsPalette", "Pianississimo (ppp)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Hardly heard, from here on."),
               QT_TRANSLATE_NOOP("EffectsPalette", "soft quiet"), "g:E52A"},
    SymbolForm{"pp", QT_TRANSLATE_NOOP("EffectsPalette", "Pianissimo (pp)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Very soft, from here on."),
               QT_TRANSLATE_NOOP("EffectsPalette", "soft quiet"), "g:E52B"},
    SymbolForm{"p", QT_TRANSLATE_NOOP("EffectsPalette", "Piano (p)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Soft, from here on."),
               QT_TRANSLATE_NOOP("EffectsPalette", "soft quiet"), "g:E520"},
    SymbolForm{"mp", QT_TRANSLATE_NOOP("EffectsPalette", "Mezzo-piano (mp)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Rather soft, from here on."),
               QT_TRANSLATE_NOOP("EffectsPalette", "medium soft"), "g:E52C"},
    SymbolForm{"mf", QT_TRANSLATE_NOOP("EffectsPalette", "Mezzo-forte (mf)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "As usual, from here on."),
               QT_TRANSLATE_NOOP("EffectsPalette", "medium normal"), "g:E52D"},
    SymbolForm{"f", QT_TRANSLATE_NOOP("EffectsPalette", "Forte (f)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Loud, from here on."),
               QT_TRANSLATE_NOOP("EffectsPalette", "loud strong"), "g:E522"},
    SymbolForm{"ff", QT_TRANSLATE_NOOP("EffectsPalette", "Fortissimo (ff)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Very loud, from here on."),
               QT_TRANSLATE_NOOP("EffectsPalette", "loud strong"), "g:E52F"},
    SymbolForm{"fff", QT_TRANSLATE_NOOP("EffectsPalette", "Fortississimo (fff)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "As loud as it gets, from here on."),
               QT_TRANSLATE_NOOP("EffectsPalette", "loud strong"), "g:E530"},
};
constexpr std::array kCrescendoForms{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Crescendo"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Louder and louder."),
               QT_TRANSLATE_NOOP("EffectsPalette", "louder grow swell hairpin <"), "i:crescendo"},
};
constexpr std::array kDiminuendoForms{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Diminuendo"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Softer and softer."),
               QT_TRANSLATE_NOOP("EffectsPalette", "softer decrescendo hairpin >"), "i:diminuendo"},
};
constexpr std::array kFadeForms{
    SymbolForm{
        "in", QT_TRANSLATE_NOOP("EffectsPalette", "Fade in"),
        QT_TRANSLATE_NOOP("EffectsPalette", "The note comes out of nothing, with no attack."),
        QT_TRANSLATE_NOOP("EffectsPalette", "volume swell violin appear"), "g:E843"},
    SymbolForm{"out", QT_TRANSLATE_NOOP("EffectsPalette", "Fade out"),
               QT_TRANSLATE_NOOP("EffectsPalette", "It sounds and dies away little by little."),
               QT_TRANSLATE_NOOP("EffectsPalette", "volume disappear"), "g:E844"},
    SymbolForm{"swell", QT_TRANSLATE_NOOP("EffectsPalette", "Volume swell"),
               QT_TRANSLATE_NOOP("EffectsPalette", "It comes out of nothing, grows and dies away."),
               QT_TRANSLATE_NOOP("EffectsPalette", "fade volume up down"), "g:E845"},
};
constexpr std::array kStressForms{
    SymbolForm{"sf", QT_TRANSLATE_NOOP("EffectsPalette", "Sforzando (sf)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "A strong accent, on this note alone."),
               QT_TRANSLATE_NOOP("EffectsPalette", "loud accent"), "g:E536"},
    SymbolForm{"sfz", QT_TRANSLATE_NOOP("EffectsPalette", "Sforzando (sfz)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Like sf, and drier still."),
               QT_TRANSLATE_NOOP("EffectsPalette", "sforzato loud accent"), "g:E539"},
    SymbolForm{"fp", QT_TRANSLATE_NOOP("EffectsPalette", "Fortepiano (fp)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "A loud attack that falls to soft at once."),
               QT_TRANSLATE_NOOP("EffectsPalette", "loud soft accent"), "g:E534"},
};
constexpr std::array kPickStrokeForms{
    SymbolForm{"down", QT_TRANSLATE_NOOP("EffectsPalette", "Down stroke"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The pick strikes towards the floor."),
               QT_TRANSLATE_NOOP("EffectsPalette", "pick downstroke plectrum"), "g:E610"},
    SymbolForm{"up", QT_TRANSLATE_NOOP("EffectsPalette", "Up stroke"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The pick strikes towards the ceiling."),
               QT_TRANSLATE_NOOP("EffectsPalette", "pick upstroke plectrum"), "g:E612"},
};
constexpr std::array kStrumForms{
    SymbolForm{"down", QT_TRANSLATE_NOOP("EffectsPalette", "Strum down"),
               QT_TRANSLATE_NOOP("EffectsPalette",
                                 "The hand goes down: from the low notes to the high ones. The "
                                 "arrow follows the strings of the tablature, so it points up."),
               QT_TRANSLATE_NOOP("EffectsPalette", "brush chord arrow"), "i:strumDown"},
    SymbolForm{"up", QT_TRANSLATE_NOOP("EffectsPalette", "Strum up"),
               QT_TRANSLATE_NOOP("EffectsPalette",
                                 "The hand goes up: from the high notes to the low ones. The arrow "
                                 "follows the strings of the tablature, so it points down."),
               QT_TRANSLATE_NOOP("EffectsPalette", "brush chord arrow"), "i:strumUp"},
};
constexpr std::array kArpeggioForms{
    SymbolForm{"up", QT_TRANSLATE_NOOP("EffectsPalette", "Roll upwards"),
               QT_TRANSLATE_NOOP("EffectsPalette",
                                 "The notes of the chord come in one by one, from low to high."),
               QT_TRANSLATE_NOOP("EffectsPalette", "arpeggio rolled chord wavy spread up"),
               "p:M7.5 21.5q-3.4-2 0-4t0-4 0-4M4 9l3.5-5.5L11 9zM15 6h7M15 12h7M15 18h7"},
    SymbolForm{"down", QT_TRANSLATE_NOOP("EffectsPalette", "Roll downwards"),
               QT_TRANSLATE_NOOP("EffectsPalette",
                                 "The notes of the chord come in one by one, from high to low."),
               QT_TRANSLATE_NOOP("EffectsPalette", "arpeggio rolled chord wavy spread down"),
               "p:M7.5 2.5q-3.4 2 0 4t0 4 0 4M4 15l3.5 5.5L11 15zM15 6h7M15 12h7M15 18h7"},
};
constexpr std::array kRasgueadoForms{
    SymbolForm{"down", QT_TRANSLATE_NOOP("EffectsPalette", "Rasgueado down"),
               QT_TRANSLATE_NOOP("EffectsPalette",
                                 "The fingers open one after another over the strings, as in "
                                 "flamenco: from the low notes to the high ones."),
               QT_TRANSLATE_NOOP("EffectsPalette", "rasg flamenco fan fingers strum"), "e:r↓"},
    SymbolForm{"up", QT_TRANSLATE_NOOP("EffectsPalette", "Rasgueado up"),
               QT_TRANSLATE_NOOP("EffectsPalette",
                                 "The fingers open one after another over the strings, as in "
                                 "flamenco: from the high notes to the low ones."),
               QT_TRANSLATE_NOOP("EffectsPalette", "rasg flamenco fan fingers strum"), "e:r↑"},
};
constexpr std::array kPickScrapeForms{
    SymbolForm{"down", QT_TRANSLATE_NOOP("EffectsPalette", "Scrape downwards"),
               QT_TRANSLATE_NOOP(
                   "EffectsPalette",
                   "The edge of the pick scratches the wound strings towards the low notes."),
               QT_TRANSLATE_NOOP("EffectsPalette", "pick scratch slide edge"),
               "p:M3 6l3 .5 0 3 3 .5 0 3 3 .5 0 3 3 .5 0 3 3 .5"},
    SymbolForm{"up", QT_TRANSLATE_NOOP("EffectsPalette", "Scrape upwards"),
               QT_TRANSLATE_NOOP(
                   "EffectsPalette",
                   "The edge of the pick scratches the wound strings towards the high notes."),
               QT_TRANSLATE_NOOP("EffectsPalette", "pick scratch slide edge"),
               "p:M3 18l3-.5 0-3 3-.5 0-3 3-.5 0-3 3-.5 0-3 3-.5"},
};
constexpr std::array kGolpeForms{
    SymbolForm{
        "on", QT_TRANSLATE_NOOP("EffectsPalette", "Golpe on the top"),
        QT_TRANSLATE_NOOP("EffectsPalette", "A tap on the top of the guitar, with the note."),
        QT_TRANSLATE_NOOP("EffectsPalette", "percussion flamenco tap body hit *"), "g:E842"},
};
constexpr std::array kTremoloForms{
    SymbolForm{
        "8", QT_TRANSLATE_NOOP("EffectsPalette", "Tremolo picking in eighths"),
        QT_TRANSLATE_NOOP("EffectsPalette", "The pick repeats the note: twice a quarter note."),
        QT_TRANSLATE_NOOP("EffectsPalette", "repeat alternate 1/8"), "i:tremolo8"},
    SymbolForm{"16", QT_TRANSLATE_NOOP("EffectsPalette", "Tremolo picking in sixteenths"),
               QT_TRANSLATE_NOOP("EffectsPalette",
                                 "The pick repeats the note: four times a quarter note."),
               QT_TRANSLATE_NOOP("EffectsPalette", "repeat fast alternate 1/16"), "i:tremolo16"},
    SymbolForm{"32", QT_TRANSLATE_NOOP("EffectsPalette", "Tremolo picking in thirty-seconds"),
               QT_TRANSLATE_NOOP("EffectsPalette",
                                 "The pick repeats the note: eight times a quarter note."),
               QT_TRANSLATE_NOOP("EffectsPalette", "repeat fast alternate 1/32"), "i:tremolo32"},
};
constexpr std::array kTapForms{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Tapping"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The picking hand taps the string on the fret."),
               QT_TRANSLATE_NOOP("EffectsPalette", "tap t right hand"), "l:T"},
    SymbolForm{"left", QT_TRANSLATE_NOOP("EffectsPalette", "Left-hand tapping"),
               QT_TRANSLATE_NOOP("EffectsPalette",
                                 "The hand on the frets strikes the string and nothing picks it."),
               QT_TRANSLATE_NOOP("EffectsPalette", "tap hammer-on from nowhere fretting"),
               "g:E840"},
};
constexpr std::array kSlapForms{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Slap"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The thumb strikes the string, as on a bass."),
               QT_TRANSLATE_NOOP("EffectsPalette", "thumb s"), "l:S"},
};
constexpr std::array kPopForms{
    SymbolForm{
        "on", QT_TRANSLATE_NOOP("EffectsPalette", "Pop"),
        QT_TRANSLATE_NOOP("EffectsPalette", "The string is pulled and let go against the neck."),
        QT_TRANSLATE_NOOP("EffectsPalette", "pull p snap"), "l:P"},
};
constexpr std::array kGraceForms{
    SymbolForm{
        "before", QT_TRANSLATE_NOOP("EffectsPalette", "Grace note"),
        QT_TRANSLATE_NOOP("EffectsPalette", "A small, very quick note right before the beat."),
        QT_TRANSLATE_NOOP("EffectsPalette", "acciaccatura small before"),
        "p:M10 15a2.5 2 0 1 1-5 0 2.5 2 0 1 1 5 0V4q1 3 4 4M6 10l8-5M6 20q6 3 12-2"},
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Grace note on the beat"),
               QT_TRANSLATE_NOOP("EffectsPalette",
                                 "The small note falls on the beat and delays the main one."),
               QT_TRANSLATE_NOOP("EffectsPalette", "appoggiatura small"),
               "p:M10 15a2.5 2 0 1 1-5 0 2.5 2 0 1 1 5 0V4q1 3 4 4M6 20q6 3 12-2"},
};
constexpr std::array kTrillForms{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Trill"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Alternates very fast with the note above."),
               QT_TRANSLATE_NOOP("EffectsPalette", "tr fast alternate shake"), "g:E566"},
};
constexpr std::array kMordentForms{
    SymbolForm{
        "on", QT_TRANSLATE_NOOP("EffectsPalette", "Mordent"),
        QT_TRANSLATE_NOOP("EffectsPalette", "Plays the note, the one below and the note again."),
        QT_TRANSLATE_NOOP("EffectsPalette", "ornament lower"), "g:E56D"},
};
constexpr std::array kUpperMordentForms{
    SymbolForm{
        "on", QT_TRANSLATE_NOOP("EffectsPalette", "Upper mordent"),
        QT_TRANSLATE_NOOP("EffectsPalette", "Plays the note, the one above and the note again."),
        QT_TRANSLATE_NOOP("EffectsPalette", "ornament inverted pralltriller"), "g:E56C"},
};
constexpr std::array kTurnForms{
    SymbolForm{
        "on", QT_TRANSLATE_NOOP("EffectsPalette", "Turn"),
        QT_TRANSLATE_NOOP("EffectsPalette", "Goes round the note: above, on it, below and on it."),
        QT_TRANSLATE_NOOP("EffectsPalette", "ornament gruppetto around"), "g:E567"},
};
constexpr std::array kInvertedTurnForms{
    SymbolForm{
        "on", QT_TRANSLATE_NOOP("EffectsPalette", "Inverted turn"),
        QT_TRANSLATE_NOOP("EffectsPalette", "Goes round the note: below, on it, above and on it."),
        QT_TRANSLATE_NOOP("EffectsPalette", "ornament inverted gruppetto around"), "g:E568"},
};
constexpr std::array kTextForms{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Text"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Writes a direction above the note."),
               QT_TRANSLATE_NOOP("EffectsPalette", "words direction note"), "t:Abc"},
};
constexpr std::array kLyricsForms{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Lyrics"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Writes the words under the notes."),
               QT_TRANSLATE_NOOP("EffectsPalette", "sing voice words syllables verse"), "i:lyrics"},
};
constexpr std::array kChordForms{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Chord"),
               QT_TRANSLATE_NOOP("EffectsPalette",
                                 "Writes the chord's name above, with its diagram if you like."),
               QT_TRANSLATE_NOOP("EffectsPalette", "symbol diagram am7 harmony"), "d:"},
};
constexpr std::array kOttavaForms{
    SymbolForm{"8va", QT_TRANSLATE_NOOP("EffectsPalette", "8va"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Sounds an octave higher than written."),
               QT_TRANSLATE_NOOP("EffectsPalette", "octave up high ottava"), "g:E511"},
    SymbolForm{"8vb", QT_TRANSLATE_NOOP("EffectsPalette", "8vb"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Sounds an octave lower than written."),
               QT_TRANSLATE_NOOP("EffectsPalette", "octave down low ottava"), "g:E51C"},
    SymbolForm{"15ma", QT_TRANSLATE_NOOP("EffectsPalette", "15ma"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Sounds two octaves higher than written."),
               QT_TRANSLATE_NOOP("EffectsPalette", "octave up high quindicesima"), "g:E515"},
    SymbolForm{"15mb", QT_TRANSLATE_NOOP("EffectsPalette", "15mb"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Sounds two octaves lower than written."),
               QT_TRANSLATE_NOOP("EffectsPalette", "octave down low quindicesima"), "g:E51D"},
};
constexpr std::array kPedalForms{
    SymbolForm{
        "down", QT_TRANSLATE_NOOP("EffectsPalette", "Pedal down"),
        QT_TRANSLATE_NOOP("EffectsPalette", "The notes keep sounding while the pedal is down."),
        QT_TRANSLATE_NOOP("EffectsPalette", "sustain ped piano hold"), "g:E650"},
    SymbolForm{
        "change", QT_TRANSLATE_NOOP("EffectsPalette", "Pedal change"),
        QT_TRANSLATE_NOOP("EffectsPalette", "The pedal comes up and goes down again at once."),
        QT_TRANSLATE_NOOP("EffectsPalette", "sustain ped piano lift"), "p:M2 17h6l4-9 4 9h6"},
};
constexpr std::array kFingeringForms{
    SymbolForm{"1", QT_TRANSLATE_NOOP("EffectsPalette", "Index (1)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The index finger holds the note down."),
               QT_TRANSLATE_NOOP("EffectsPalette", "fingering left hand"), "l:1"},
    SymbolForm{"2", QT_TRANSLATE_NOOP("EffectsPalette", "Middle (2)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The middle finger holds the note down."),
               QT_TRANSLATE_NOOP("EffectsPalette", "fingering middle left hand"), "l:2"},
    SymbolForm{"3", QT_TRANSLATE_NOOP("EffectsPalette", "Ring (3)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The ring finger holds the note down."),
               QT_TRANSLATE_NOOP("EffectsPalette", "fingering left hand"), "l:3"},
    SymbolForm{"4", QT_TRANSLATE_NOOP("EffectsPalette", "Little (4)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The little finger holds the note down."),
               QT_TRANSLATE_NOOP("EffectsPalette", "fingering left hand"), "l:4"},
    SymbolForm{
        "T", QT_TRANSLATE_NOOP("EffectsPalette", "Thumb (T)"),
        QT_TRANSLATE_NOOP("EffectsPalette", "The thumb holds the note down from over the neck."),
        QT_TRANSLATE_NOOP("EffectsPalette", "fingering left hand"), "l:T"},
};
constexpr std::array kPluckForms{
    SymbolForm{"p", QT_TRANSLATE_NOOP("EffectsPalette", "Thumb (p)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The thumb plucks the string."),
               QT_TRANSLATE_NOOP("EffectsPalette", "fingerpicking pima right hand"), "e:p"},
    SymbolForm{"i", QT_TRANSLATE_NOOP("EffectsPalette", "Index (i)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The index finger plucks the string."),
               QT_TRANSLATE_NOOP("EffectsPalette", "fingerpicking pima right hand"), "e:i"},
    SymbolForm{"m", QT_TRANSLATE_NOOP("EffectsPalette", "Middle (m)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The middle finger plucks the string."),
               QT_TRANSLATE_NOOP("EffectsPalette", "fingerpicking pima right hand"), "e:m"},
    SymbolForm{"a", QT_TRANSLATE_NOOP("EffectsPalette", "Ring (a)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The ring finger plucks the string."),
               QT_TRANSLATE_NOOP("EffectsPalette", "fingerpicking pima right hand"), "e:a"},
    SymbolForm{"c", QT_TRANSLATE_NOOP("EffectsPalette", "Little (c)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The little finger plucks the string."),
               QT_TRANSLATE_NOOP("EffectsPalette", "fingerpicking pima right hand"), "e:c"},
};
constexpr std::array kMeasureForms{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Key, time and tempo"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Opens the measure's settings."),
               QT_TRANSLATE_NOOP("EffectsPalette", "signature clef tuning swing 3/4 bpm"),
               "i:measure"},
};
constexpr std::array kSectionForms{
    SymbolForm{
        "on", QT_TRANSLATE_NOOP("EffectsPalette", "Section name"),
        QT_TRANSLATE_NOOP("EffectsPalette", "Names the part that starts here, such as “Verse”."),
        QT_TRANSLATE_NOOP("EffectsPalette", "verse chorus intro rehearsal mark"), "b:A"},
};
constexpr std::array kRepeatStartForms{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Repeat start"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The repeat comes back to here."),
               QT_TRANSLATE_NOOP("EffectsPalette", "barline open |:"), "i:repeatStart"},
};
constexpr std::array kRepeatEndForms{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Repeat end"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Goes back to the repeat start."),
               QT_TRANSLATE_NOOP("EffectsPalette", "barline close :|"), "i:repeatEnd"},
};
constexpr std::array kDoubleBarlineForms{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Double barline"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Separates two parts of the song."),
               QT_TRANSLATE_NOOP("EffectsPalette", "section ||"), "i:doubleBar"},
};
constexpr std::array kEndingForms{
    SymbolForm{"1", QT_TRANSLATE_NOOP("EffectsPalette", "First ending"),
               QT_TRANSLATE_NOOP("EffectsPalette", "This measure is played only the first time."),
               QT_TRANSLATE_NOOP("EffectsPalette", "volta repeat bracket"), "v:1."},
    SymbolForm{"2", QT_TRANSLATE_NOOP("EffectsPalette", "Second ending"),
               QT_TRANSLATE_NOOP("EffectsPalette", "This measure is played only the second time."),
               QT_TRANSLATE_NOOP("EffectsPalette", "volta repeat bracket"), "v:2."},
    SymbolForm{"3", QT_TRANSLATE_NOOP("EffectsPalette", "Third ending"),
               QT_TRANSLATE_NOOP("EffectsPalette", "This measure is played only the third time."),
               QT_TRANSLATE_NOOP("EffectsPalette", "volta repeat bracket"), "v:3."},
};
constexpr std::array kSimileForms{
    SymbolForm{"1", QT_TRANSLATE_NOOP("EffectsPalette", "Repeat one measure"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Sounds as the measure before."),
               QT_TRANSLATE_NOOP("EffectsPalette", "simile percent % same"), "g:E500"},
    SymbolForm{"2", QT_TRANSLATE_NOOP("EffectsPalette", "Repeat two measures"),
               QT_TRANSLATE_NOOP("EffectsPalette", "They sound as the two measures before."),
               QT_TRANSLATE_NOOP("EffectsPalette", "simile percent % same"), "g:E501"},
};
constexpr std::array kSignForms{
    SymbolForm{"segno", QT_TRANSLATE_NOOP("EffectsPalette", "Segno"),
               QT_TRANSLATE_NOOP("EffectsPalette", "D.S. comes back to here."),
               QT_TRANSLATE_NOOP("EffectsPalette", "sign s dal"), "g:E047"},
    SymbolForm{"coda", QT_TRANSLATE_NOOP("EffectsPalette", "Coda"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The ending starts here."),
               QT_TRANSLATE_NOOP("EffectsPalette", "sign ending o"), "g:E048"},
};
constexpr std::array kJumpForms{
    SymbolForm{"dc", QT_TRANSLATE_NOOP("EffectsPalette", "D.C."),
               QT_TRANSLATE_NOOP("EffectsPalette", "After this measure, back to the start."),
               QT_TRANSLATE_NOOP("EffectsPalette", "jump da capo"), "t:D.C."},
    SymbolForm{"dc-fine", QT_TRANSLATE_NOOP("EffectsPalette", "D.C. al Fine"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Back to the start, ending at “Fine”."),
               QT_TRANSLATE_NOOP("EffectsPalette", "jump da capo"), "t:D.C."},
    SymbolForm{
        "dc-coda", QT_TRANSLATE_NOOP("EffectsPalette", "D.C. al Coda"),
        QT_TRANSLATE_NOOP("EffectsPalette", "Back to the start, then to the coda at “To Coda”."),
        QT_TRANSLATE_NOOP("EffectsPalette", "jump da capo"), "t:D.C."},
    SymbolForm{"ds", QT_TRANSLATE_NOOP("EffectsPalette", "D.S."),
               QT_TRANSLATE_NOOP("EffectsPalette", "After this measure, back to the segno."),
               QT_TRANSLATE_NOOP("EffectsPalette", "jump dal segno"), "t:D.S."},
    SymbolForm{"ds-fine", QT_TRANSLATE_NOOP("EffectsPalette", "D.S. al Fine"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Back to the segno, ending at “Fine”."),
               QT_TRANSLATE_NOOP("EffectsPalette", "jump dal segno"), "t:D.S."},
    SymbolForm{
        "ds-coda", QT_TRANSLATE_NOOP("EffectsPalette", "D.S. al Coda"),
        QT_TRANSLATE_NOOP("EffectsPalette", "Back to the segno, then to the coda at “To Coda”."),
        QT_TRANSLATE_NOOP("EffectsPalette", "jump dal segno"), "t:D.S."},
    SymbolForm{"to-coda", QT_TRANSLATE_NOOP("EffectsPalette", "To Coda"),
               QT_TRANSLATE_NOOP("EffectsPalette", "After the jump, from here to the coda."),
               QT_TRANSLATE_NOOP("EffectsPalette", "jump coda"), "t:→ O"},
    SymbolForm{"fine", QT_TRANSLATE_NOOP("EffectsPalette", "Fine"),
               QT_TRANSLATE_NOOP("EffectsPalette", "After the jump, the music ends here."),
               QT_TRANSLATE_NOOP("EffectsPalette", "jump end"), "t:Fine"},
};
constexpr std::array kMeasureBeforeForms{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Measure before"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Adds an empty measure before this one."),
               QT_TRANSLATE_NOOP("EffectsPalette", "insert new add"), "p:M20 4v16M3 12h10M8 7v10"},
};
constexpr std::array kMeasureAfterForms{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Measure after"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Adds an empty measure after this one."),
               QT_TRANSLATE_NOOP("EffectsPalette", "insert new add"), "p:M4 4v16M11 12h10M16 7v10"},
};
constexpr std::array kRemoveMeasureForms{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Remove measure"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Takes this measure off every track."),
               QT_TRANSLATE_NOOP("EffectsPalette", "delete erase"), "i:trash"},
};
constexpr std::array kSystemBreakForms{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "System break"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Starts a new line at this measure."),
               QT_TRANSLATE_NOOP("EffectsPalette", "line"), "i:systemBreak"},
};
constexpr std::array kPageBreakForms{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Page break"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Starts a new page at this measure."),
               QT_TRANSLATE_NOOP("EffectsPalette", "sheet"), "i:pageBreak"},
};
constexpr std::array kKeepWithForms{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Keep together"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Does not part it from the measure before."),
               QT_TRANSLATE_NOOP("EffectsPalette", "join line"), "i:keepWith"},
};
constexpr std::array kHiHatForms{
    SymbolForm{"closed", QT_TRANSLATE_NOOP("EffectsPalette", "Closed hi-hat"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Dry and short."),
               QT_TRANSLATE_NOOP("EffectsPalette", "hihat pedal +"), "p:M12 5v14M5 12h14"},
    SymbolForm{"half", QT_TRANSLATE_NOOP("EffectsPalette", "Half-open hi-hat"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The cymbals brush each other and sizzle."),
               QT_TRANSLATE_NOOP("EffectsPalette", "hihat sizzle half"),
               "p:M12 5a7 7 0 1 0 .1 0M5.5 18.5l13-13"},
    SymbolForm{"open", QT_TRANSLATE_NOOP("EffectsPalette", "Open hi-hat"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The pedal is let go and the cymbals ring."),
               QT_TRANSLATE_NOOP("EffectsPalette", "hihat ring"), "p:M12 5a7 7 0 1 0 .1 0"},
};
constexpr std::array kSnareForms{
    SymbolForm{
        "side", QT_TRANSLATE_NOOP("EffectsPalette", "Side stick"),
        QT_TRANSLATE_NOOP("EffectsPalette",
                          "The stick lies on the drum and hits only the rim: a wooden sound."),
        QT_TRANSLATE_NOOP("EffectsPalette", "cross rim click wood"), "g:E0B3"},
    SymbolForm{
        "rim", QT_TRANSLATE_NOOP("EffectsPalette", "Rimshot"),
        QT_TRANSLATE_NOOP("EffectsPalette", "Rim and head at once: the loudest, brightest hit."),
        QT_TRANSLATE_NOOP("EffectsPalette", "snare head loud"), "g:E0D1"},
};
constexpr std::array kCymbalForms{
    SymbolForm{
        "bell", QT_TRANSLATE_NOOP("EffectsPalette", "Ride bell"),
        QT_TRANSLATE_NOOP("EffectsPalette", "The middle of the cymbal is hit: clear, like a bell."),
        QT_TRANSLATE_NOOP("EffectsPalette", "cup"), "g:E0DB"},
    SymbolForm{"choke", QT_TRANSLATE_NOOP("EffectsPalette", "Choked cymbal"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The cymbal is hit and held: it stops at once."),
               QT_TRANSLATE_NOOP("EffectsPalette", "mute grab stop crash"),
               "p:M5 12h14M12 5v14M7 7l10 10M17 7L7 17"},
};
constexpr std::array kStickingForms{
    SymbolForm{"right", QT_TRANSLATE_NOOP("EffectsPalette", "Right hand (R)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The right hand plays this stroke."),
               QT_TRANSLATE_NOOP("EffectsPalette", "sticking stick right"), "l:R"},
    SymbolForm{"left", QT_TRANSLATE_NOOP("EffectsPalette", "Left hand (L)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The left hand plays this stroke."),
               QT_TRANSLATE_NOOP("EffectsPalette", "sticking stick left"), "l:L"},
};
constexpr std::array kPizzicatoForms{
    SymbolForm{"pizzicato", QT_TRANSLATE_NOOP("EffectsPalette", "Pizzicato"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The finger plucks the string, from here on."),
               QT_TRANSLATE_NOOP("EffectsPalette", "pizz pluck finger"), "e:pizz"},
    SymbolForm{"arco", QT_TRANSLATE_NOOP("EffectsPalette", "With the bow"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Back to playing with the bow."),
               QT_TRANSLATE_NOOP("EffectsPalette", "arco bowed"), "e:arco"},
};
constexpr std::array kBendAmounts{50, 100, 200, 300, 400};
constexpr std::array kWhammyAmounts{100, 200, 300, 400, 600};

// Every symbol, in the order of Symbol.
constexpr std::array kSymbols{
    SymbolEntry{.symbol = Symbol::Tie,
                .id = "tie",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Tie"),
                .scope = SymbolScope::Note,
                .forms = kTieForms,
                .effect = core::NoteEffect::Tie},
    SymbolEntry{.symbol = Symbol::Legato,
                .id = "legato",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Hammer-on or pull-off"),
                .scope = SymbolScope::Note,
                .forms = kLegatoForms,
                .effect = core::NoteEffect::Legato},
    SymbolEntry{.symbol = Symbol::Slide,
                .id = "slide",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Slide to the next note"),
                .scope = SymbolScope::Note,
                .forms = kSlideForms,
                .effect = core::NoteEffect::Slide},
    SymbolEntry{.symbol = Symbol::SlideIn,
                .id = "slide-in",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Slide in"),
                .scope = SymbolScope::Note,
                .forms = kSlideInForms},
    SymbolEntry{.symbol = Symbol::SlideOut,
                .id = "slide-out",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Slide out"),
                .scope = SymbolScope::Note,
                .forms = kSlideOutForms},
    SymbolEntry{.symbol = Symbol::Slur,
                .id = "slur",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Slur"),
                .scope = SymbolScope::Beat,
                .forms = kSlurForms},
    SymbolEntry{.symbol = Symbol::Bend,
                .id = "bend",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Bend"),
                .scope = SymbolScope::Note,
                .forms = kBendForms,
                .amounts = kBendAmounts,
                .amount = 200,
                .effect = core::NoteEffect::Bend},
    SymbolEntry{.symbol = Symbol::Vibrato,
                .id = "vibrato",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Vibrato"),
                .scope = SymbolScope::Note,
                .forms = kVibratoForms,
                .effect = core::NoteEffect::Vibrato},
    SymbolEntry{.symbol = Symbol::Whammy,
                .id = "whammy",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Whammy bar"),
                .scope = SymbolScope::Beat,
                .forms = kWhammyForms,
                .amounts = kWhammyAmounts,
                .amount = 200},
    SymbolEntry{.symbol = Symbol::PalmMute,
                .id = "palm-mute",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Palm mute"),
                .scope = SymbolScope::Note,
                .forms = kPalmMuteForms,
                .effect = core::NoteEffect::PalmMute},
    SymbolEntry{.symbol = Symbol::DeadNote,
                .id = "dead-note",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Dead note"),
                .scope = SymbolScope::Note,
                .forms = kDeadNoteForms,
                .effect = core::NoteEffect::DeadNote},
    SymbolEntry{.symbol = Symbol::LetRing,
                .id = "let-ring",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Let ring"),
                .scope = SymbolScope::Note,
                .forms = kLetRingForms,
                .effect = core::NoteEffect::LetRing},
    SymbolEntry{.symbol = Symbol::Ghost,
                .id = "ghost",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Ghost note"),
                .scope = SymbolScope::Note,
                .forms = kGhostForms,
                .effect = core::NoteEffect::Ghost},
    SymbolEntry{.symbol = Symbol::Harmonic,
                .id = "harmonic",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Harmonic"),
                .scope = SymbolScope::Note,
                .forms = kHarmonicForms,
                .effect = core::NoteEffect::Harmonic},
    SymbolEntry{.symbol = Symbol::Wah,
                .id = "wah",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Wah pedal"),
                .scope = SymbolScope::Beat,
                .forms = kWahForms},
    SymbolEntry{.symbol = Symbol::Accent,
                .id = "accent",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Accent"),
                .scope = SymbolScope::Note,
                .forms = kAccentForms,
                .effect = core::NoteEffect::Accent},
    SymbolEntry{.symbol = Symbol::Marcato,
                .id = "marcato",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Marcato"),
                .scope = SymbolScope::Note,
                .forms = kMarcatoForms},
    SymbolEntry{.symbol = Symbol::Staccato,
                .id = "staccato",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Staccato"),
                .scope = SymbolScope::Note,
                .forms = kStaccatoForms,
                .effect = core::NoteEffect::Staccato},
    SymbolEntry{.symbol = Symbol::Staccatissimo,
                .id = "staccatissimo",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Staccatissimo"),
                .scope = SymbolScope::Note,
                .forms = kStaccatissimoForms,
                .effect = core::NoteEffect::Staccatissimo},
    SymbolEntry{.symbol = Symbol::Tenuto,
                .id = "tenuto",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Tenuto"),
                .scope = SymbolScope::Note,
                .forms = kTenutoForms,
                .effect = core::NoteEffect::Tenuto},
    SymbolEntry{.symbol = Symbol::Fermata,
                .id = "fermata",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Fermata"),
                .scope = SymbolScope::Beat,
                .forms = kFermataForms,
                .usual = 1},
    SymbolEntry{.symbol = Symbol::Breath,
                .id = "breath",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Breath mark"),
                .scope = SymbolScope::Beat,
                .forms = kBreathForms},
    SymbolEntry{.symbol = Symbol::Caesura,
                .id = "caesura",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Caesura"),
                .scope = SymbolScope::Beat,
                .forms = kCaesuraForms},
    SymbolEntry{.symbol = Symbol::Dynamic,
                .id = "dynamic",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Dynamic"),
                .scope = SymbolScope::Note,
                .forms = kDynamicForms,
                .usual = 4},
    SymbolEntry{.symbol = Symbol::Crescendo,
                .id = "crescendo",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Crescendo"),
                .scope = SymbolScope::Beat,
                .forms = kCrescendoForms},
    SymbolEntry{.symbol = Symbol::Diminuendo,
                .id = "diminuendo",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Diminuendo"),
                .scope = SymbolScope::Beat,
                .forms = kDiminuendoForms},
    SymbolEntry{.symbol = Symbol::Fade,
                .id = "fade",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Volume in the note"),
                .scope = SymbolScope::Beat,
                .forms = kFadeForms},
    SymbolEntry{.symbol = Symbol::Stress,
                .id = "stress",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Sudden stress"),
                .scope = SymbolScope::Beat,
                .forms = kStressForms},
    SymbolEntry{.symbol = Symbol::PickStroke,
                .id = "pick-stroke",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Pick stroke"),
                .scope = SymbolScope::Beat,
                .forms = kPickStrokeForms},
    SymbolEntry{.symbol = Symbol::Strum,
                .id = "strum",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Strum"),
                .scope = SymbolScope::Beat,
                .forms = kStrumForms},
    SymbolEntry{.symbol = Symbol::Arpeggio,
                .id = "arpeggio",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Arpeggio"),
                .scope = SymbolScope::Beat,
                .forms = kArpeggioForms},
    SymbolEntry{.symbol = Symbol::Rasgueado,
                .id = "rasgueado",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Rasgueado"),
                .scope = SymbolScope::Beat,
                .forms = kRasgueadoForms},
    SymbolEntry{.symbol = Symbol::PickScrape,
                .id = "pick-scrape",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Pick scrape"),
                .scope = SymbolScope::Beat,
                .forms = kPickScrapeForms},
    SymbolEntry{.symbol = Symbol::Golpe,
                .id = "golpe",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Golpe on the top"),
                .scope = SymbolScope::Beat,
                .forms = kGolpeForms},
    SymbolEntry{.symbol = Symbol::Tremolo,
                .id = "tremolo",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Tremolo picking"),
                .scope = SymbolScope::Beat,
                .forms = kTremoloForms},
    SymbolEntry{.symbol = Symbol::Tap,
                .id = "tap",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Tapping"),
                .scope = SymbolScope::Beat,
                .forms = kTapForms},
    SymbolEntry{.symbol = Symbol::Slap,
                .id = "slap",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Slap"),
                .scope = SymbolScope::Beat,
                .forms = kSlapForms},
    SymbolEntry{.symbol = Symbol::Pop,
                .id = "pop",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Pop"),
                .scope = SymbolScope::Beat,
                .forms = kPopForms},
    SymbolEntry{.symbol = Symbol::Grace,
                .id = "grace",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Grace note"),
                .scope = SymbolScope::Beat,
                .forms = kGraceForms},
    SymbolEntry{.symbol = Symbol::Trill,
                .id = "trill",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Trill"),
                .scope = SymbolScope::Note,
                .forms = kTrillForms},
    SymbolEntry{.symbol = Symbol::Mordent,
                .id = "mordent",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Mordent"),
                .scope = SymbolScope::Note,
                .forms = kMordentForms},
    SymbolEntry{.symbol = Symbol::UpperMordent,
                .id = "upper-mordent",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Upper mordent"),
                .scope = SymbolScope::Note,
                .forms = kUpperMordentForms},
    SymbolEntry{.symbol = Symbol::Turn,
                .id = "turn",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Turn"),
                .scope = SymbolScope::Note,
                .forms = kTurnForms},
    SymbolEntry{.symbol = Symbol::InvertedTurn,
                .id = "inverted-turn",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Inverted turn"),
                .scope = SymbolScope::Note,
                .forms = kInvertedTurnForms},
    SymbolEntry{.symbol = Symbol::Text,
                .id = "text",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Text"),
                .scope = SymbolScope::Action,
                .forms = kTextForms,
                .command = "edit.text"},
    SymbolEntry{.symbol = Symbol::Lyrics,
                .id = "lyrics",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Lyrics"),
                .scope = SymbolScope::Action,
                .forms = kLyricsForms,
                .command = "edit.lyrics"},
    SymbolEntry{.symbol = Symbol::Chord,
                .id = "chord",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Chord"),
                .scope = SymbolScope::Action,
                .forms = kChordForms,
                .command = "edit.chord"},
    SymbolEntry{.symbol = Symbol::Ottava,
                .id = "ottava",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Octave line"),
                .scope = SymbolScope::Beat,
                .forms = kOttavaForms},
    SymbolEntry{.symbol = Symbol::Pedal,
                .id = "pedal",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Sustain pedal"),
                .scope = SymbolScope::Beat,
                .forms = kPedalForms},
    SymbolEntry{.symbol = Symbol::Fingering,
                .id = "fingering",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Fretting finger"),
                .scope = SymbolScope::Note,
                .forms = kFingeringForms},
    SymbolEntry{.symbol = Symbol::Pluck,
                .id = "pluck",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Plucking finger"),
                .scope = SymbolScope::Note,
                .forms = kPluckForms},
    SymbolEntry{.symbol = Symbol::Measure,
                .id = "measure",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Key, time and tempo"),
                .scope = SymbolScope::Action,
                .forms = kMeasureForms,
                .command = "edit.measure"},
    SymbolEntry{.symbol = Symbol::Section,
                .id = "section",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Section name"),
                .scope = SymbolScope::Action,
                .forms = kSectionForms},
    SymbolEntry{.symbol = Symbol::RepeatStart,
                .id = "repeat-start",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Repeat start"),
                .scope = SymbolScope::Measure,
                .forms = kRepeatStartForms},
    SymbolEntry{.symbol = Symbol::RepeatEnd,
                .id = "repeat-end",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Repeat end"),
                .scope = SymbolScope::Measure,
                .forms = kRepeatEndForms},
    SymbolEntry{.symbol = Symbol::DoubleBarline,
                .id = "double-barline",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Double barline"),
                .scope = SymbolScope::Measure,
                .forms = kDoubleBarlineForms},
    SymbolEntry{.symbol = Symbol::Ending,
                .id = "ending",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Ending"),
                .scope = SymbolScope::Measure,
                .forms = kEndingForms},
    SymbolEntry{.symbol = Symbol::Simile,
                .id = "simile",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Repeat what came before"),
                .scope = SymbolScope::Measure,
                .forms = kSimileForms},
    SymbolEntry{.symbol = Symbol::Sign,
                .id = "sign",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Sign"),
                .scope = SymbolScope::Measure,
                .forms = kSignForms},
    SymbolEntry{.symbol = Symbol::Jump,
                .id = "jump",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Jump"),
                .scope = SymbolScope::Measure,
                .forms = kJumpForms},
    SymbolEntry{.symbol = Symbol::MeasureBefore,
                .id = "measure-before",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Measure before"),
                .scope = SymbolScope::Action,
                .forms = kMeasureBeforeForms,
                .command = "edit.insertMeasure"},
    SymbolEntry{.symbol = Symbol::MeasureAfter,
                .id = "measure-after",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Measure after"),
                .scope = SymbolScope::Action,
                .forms = kMeasureAfterForms},
    SymbolEntry{.symbol = Symbol::RemoveMeasure,
                .id = "remove-measure",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Remove measure"),
                .scope = SymbolScope::Action,
                .forms = kRemoveMeasureForms,
                .command = "edit.deleteMeasure"},
    SymbolEntry{.symbol = Symbol::SystemBreak,
                .id = "system-break",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "System break"),
                .scope = SymbolScope::Measure,
                .forms = kSystemBreakForms,
                .command = "layout.systemBreak"},
    SymbolEntry{.symbol = Symbol::PageBreak,
                .id = "page-break",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Page break"),
                .scope = SymbolScope::Measure,
                .forms = kPageBreakForms,
                .command = "layout.pageBreak"},
    SymbolEntry{.symbol = Symbol::KeepWith,
                .id = "keep-with",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Keep together"),
                .scope = SymbolScope::Measure,
                .forms = kKeepWithForms,
                .command = "layout.keepWithBefore"},
    SymbolEntry{.symbol = Symbol::HiHat,
                .id = "hi-hat",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Hi-hat"),
                .scope = SymbolScope::Note,
                .forms = kHiHatForms,
                .usual = 2},
    SymbolEntry{.symbol = Symbol::Snare,
                .id = "snare",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Snare stroke"),
                .scope = SymbolScope::Note,
                .forms = kSnareForms},
    SymbolEntry{.symbol = Symbol::Cymbal,
                .id = "cymbal",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Cymbal stroke"),
                .scope = SymbolScope::Note,
                .forms = kCymbalForms},
    SymbolEntry{.symbol = Symbol::Sticking,
                .id = "sticking",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Hand"),
                .scope = SymbolScope::Note,
                .forms = kStickingForms},
    SymbolEntry{.symbol = Symbol::Pizzicato,
                .id = "pizzicato",
                .name = QT_TRANSLATE_NOOP("EffectsPalette", "Pizzicato and bow"),
                .scope = SymbolScope::Beat,
                .forms = kPizzicatoForms},
};

// What some players call a symbol, and the forms it has for them.
constexpr std::array kCalled0{
    SymbolForm{
        "shift", QT_TRANSLATE_NOOP("EffectsPalette", "Glissando"),
        QT_TRANSLATE_NOOP("EffectsPalette", "Slides to the next note, which is struck again."),
        QT_TRANSLATE_NOOP("EffectsPalette", "portamento slide"), "i:slide"},
    SymbolForm{"legato", QT_TRANSLATE_NOOP("EffectsPalette", "Legato glissando"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Slides to the next note with no new attack."),
               QT_TRANSLATE_NOOP("EffectsPalette", "portamento slide"), "i:slideLegato"},
};
constexpr std::array kCalled1{
    SymbolForm{
        "shift", QT_TRANSLATE_NOOP("EffectsPalette", "Glissando"),
        QT_TRANSLATE_NOOP("EffectsPalette", "Slides to the next note, which is struck again."),
        QT_TRANSLATE_NOOP("EffectsPalette", "portamento slide"), "i:slide"},
};
constexpr std::array kCalled2{
    SymbolForm{"below", QT_TRANSLATE_NOOP("EffectsPalette", "Scoop"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Starts a little low and goes up to the note."),
               QT_TRANSLATE_NOOP("EffectsPalette", "enter below"), "i:slideInBelow"},
    SymbolForm{
        "above", QT_TRANSLATE_NOOP("EffectsPalette", "Plop"),
        QT_TRANSLATE_NOOP("EffectsPalette", "Starts a little high and comes down to the note."),
        QT_TRANSLATE_NOOP("EffectsPalette", "enter above"), "i:slideInAbove"},
};
constexpr std::array kCalled3{
    SymbolForm{
        "down", QT_TRANSLATE_NOOP("EffectsPalette", "Fall"),
        QT_TRANSLATE_NOOP("EffectsPalette", "Leaves the note and falls towards the low ones."),
        QT_TRANSLATE_NOOP("EffectsPalette", "drop leave"), "i:slideOutDown"},
    SymbolForm{
        "up", QT_TRANSLATE_NOOP("EffectsPalette", "Doit"),
        QT_TRANSLATE_NOOP("EffectsPalette", "Leaves the note and rises towards the high ones."),
        QT_TRANSLATE_NOOP("EffectsPalette", "rise leave"), "i:slideOutUp"},
};
constexpr std::array kCalled4{
    SymbolForm{"slight", QT_TRANSLATE_NOOP("EffectsPalette", "Slight vibrato"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The note wavers a little."),
               QT_TRANSLATE_NOOP("EffectsPalette", "shake waver"), "i:vibrato"},
    SymbolForm{"wide", QT_TRANSLATE_NOOP("EffectsPalette", "Wide vibrato"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The note wavers a great deal."),
               QT_TRANSLATE_NOOP("EffectsPalette", "shake waver strong"), "i:vibratoWide"},
};
constexpr std::array kCalled5{
    SymbolForm{"down", QT_TRANSLATE_NOOP("EffectsPalette", "Down bow"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The bow is drawn from the frog to the tip."),
               QT_TRANSLATE_NOOP("EffectsPalette", "pull"), "g:E610"},
    SymbolForm{"up", QT_TRANSLATE_NOOP("EffectsPalette", "Up bow"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The bow is pushed from the tip to the frog."),
               QT_TRANSLATE_NOOP("EffectsPalette", "push"), "g:E612"},
};
constexpr std::array kCalled6{
    SymbolForm{"8", QT_TRANSLATE_NOOP("EffectsPalette", "Bow tremolo in eighths"),
               QT_TRANSLATE_NOOP("EffectsPalette",
                                 "Very short bows, one after another: twice a quarter note."),
               QT_TRANSLATE_NOOP("EffectsPalette", "repeat fast 1/8"), "i:tremolo8"},
    SymbolForm{"16", QT_TRANSLATE_NOOP("EffectsPalette", "Bow tremolo in sixteenths"),
               QT_TRANSLATE_NOOP("EffectsPalette",
                                 "Very short bows, one after another: four times a quarter note."),
               QT_TRANSLATE_NOOP("EffectsPalette", "repeat fast 1/16"), "i:tremolo16"},
    SymbolForm{"32", QT_TRANSLATE_NOOP("EffectsPalette", "Bow tremolo in thirty-seconds"),
               QT_TRANSLATE_NOOP("EffectsPalette",
                                 "Very short bows, one after another: eight times a quarter note."),
               QT_TRANSLATE_NOOP("EffectsPalette", "repeat fast 1/32"), "i:tremolo32"},
};
constexpr std::array kCalled7{
    SymbolForm{"8", QT_TRANSLATE_NOOP("EffectsPalette", "Tremolo in eighths"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Repeats the note: twice a quarter note."),
               QT_TRANSLATE_NOOP("EffectsPalette", "repeat fast 1/8"), "i:tremolo8"},
    SymbolForm{"16", QT_TRANSLATE_NOOP("EffectsPalette", "Tremolo in sixteenths"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Repeats the note: four times a quarter note."),
               QT_TRANSLATE_NOOP("EffectsPalette", "repeat fast 1/16"), "i:tremolo16"},
    SymbolForm{"32", QT_TRANSLATE_NOOP("EffectsPalette", "Tremolo in thirty-seconds"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Repeats the note: eight times a quarter note."),
               QT_TRANSLATE_NOOP("EffectsPalette", "repeat fast 1/32"), "i:tremolo32"},
};
constexpr std::array kCalled8{
    SymbolForm{"8", QT_TRANSLATE_NOOP("EffectsPalette", "Roll in eighths"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Repeats the stroke: twice a quarter note."),
               QT_TRANSLATE_NOOP("EffectsPalette", "repeat fast 1/8"), "i:tremolo8"},
    SymbolForm{
        "16", QT_TRANSLATE_NOOP("EffectsPalette", "Roll in sixteenths"),
        QT_TRANSLATE_NOOP("EffectsPalette", "Repeats the stroke: four times a quarter note."),
        QT_TRANSLATE_NOOP("EffectsPalette", "repeat fast 1/16"), "i:tremolo16"},
    SymbolForm{
        "32", QT_TRANSLATE_NOOP("EffectsPalette", "Roll in thirty-seconds"),
        QT_TRANSLATE_NOOP("EffectsPalette", "Repeats the stroke: eight times a quarter note."),
        QT_TRANSLATE_NOOP("EffectsPalette", "repeat fast 1/32"), "i:tremolo32"},
    SymbolForm{
        "buzz", QT_TRANSLATE_NOOP("EffectsPalette", "Buzz roll"),
        QT_TRANSLATE_NOOP("EffectsPalette", "The sticks bounce and the strokes are not counted."),
        QT_TRANSLATE_NOOP("EffectsPalette", "press z bounce"), "g:E22A"},
};
constexpr std::array kCalled9{
    SymbolForm{"32", QT_TRANSLATE_NOOP("EffectsPalette", "Flutter-tongue"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The tongue flutters, like a long rolled r."),
               QT_TRANSLATE_NOOP("EffectsPalette", "flatterzunge growl"), "i:tremolo32"},
};
constexpr std::array kCalled10{
    SymbolForm{"1", QT_TRANSLATE_NOOP("EffectsPalette", "Thumb (1)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The thumb plays the note."),
               QT_TRANSLATE_NOOP("EffectsPalette", "fingering hand"), "l:1"},
    SymbolForm{"2", QT_TRANSLATE_NOOP("EffectsPalette", "Index (2)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The index finger plays the note."),
               QT_TRANSLATE_NOOP("EffectsPalette", "fingering hand"), "l:2"},
    SymbolForm{"3", QT_TRANSLATE_NOOP("EffectsPalette", "Middle (3)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The middle finger plays the note."),
               QT_TRANSLATE_NOOP("EffectsPalette", "fingering hand"), "l:3"},
    SymbolForm{"4", QT_TRANSLATE_NOOP("EffectsPalette", "Ring (4)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The ring finger plays the note."),
               QT_TRANSLATE_NOOP("EffectsPalette", "fingering hand"), "l:4"},
    SymbolForm{"5", QT_TRANSLATE_NOOP("EffectsPalette", "Little (5)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The little finger plays the note."),
               QT_TRANSLATE_NOOP("EffectsPalette", "fingering hand"), "l:5"},
};
constexpr std::array kCalled11{
    SymbolForm{"1", QT_TRANSLATE_NOOP("EffectsPalette", "Index (1)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The index finger holds the note down."),
               QT_TRANSLATE_NOOP("EffectsPalette", "fingering left hand"), "l:1"},
    SymbolForm{"2", QT_TRANSLATE_NOOP("EffectsPalette", "Middle (2)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The middle finger holds the note down."),
               QT_TRANSLATE_NOOP("EffectsPalette", "fingering middle left hand"), "l:2"},
    SymbolForm{"3", QT_TRANSLATE_NOOP("EffectsPalette", "Ring (3)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The ring finger holds the note down."),
               QT_TRANSLATE_NOOP("EffectsPalette", "fingering left hand"), "l:3"},
    SymbolForm{"4", QT_TRANSLATE_NOOP("EffectsPalette", "Little (4)"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The little finger holds the note down."),
               QT_TRANSLATE_NOOP("EffectsPalette", "fingering left hand"), "l:4"},
};
constexpr std::array kCalled12{
    SymbolForm{"before", QT_TRANSLATE_NOOP("EffectsPalette", "Flam"),
               QT_TRANSLATE_NOOP("EffectsPalette", "One small stroke right before the main one."),
               QT_TRANSLATE_NOOP("EffectsPalette", "grace small before"),
               "p:M10 15a2.5 2 0 1 1-5 0 2.5 2 0 1 1 5 0V4q1 3 4 4M6 10l8-5M6 20q6 3 12-2"},
    SymbolForm{"drag", QT_TRANSLATE_NOOP("EffectsPalette", "Drag"),
               QT_TRANSLATE_NOOP("EffectsPalette", "Two small strokes right before the main one."),
               QT_TRANSLATE_NOOP("EffectsPalette", "ruff grace small"),
               "p:M9 17a2.2 1.8 0 1 1-4.4 0 2.2 1.8 0 1 1 4.4 0V6M18 17a2.2 1.8 0 1 1-4.4 0 2.2 "
               "1.8 0 1 1 4.4 0V6M9 6.6h9"},
};
constexpr std::array kCalled13{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Let ring"),
               QT_TRANSLATE_NOOP("EffectsPalette", "The cymbal rings on until it dies away."),
               QT_TRANSLATE_NOOP("EffectsPalette", "sustain cymbal"), "i:letRing"},
};
constexpr std::array kCalled14{
    SymbolForm{"on", QT_TRANSLATE_NOOP("EffectsPalette", "Ghost note"),
               QT_TRANSLATE_NOOP("EffectsPalette", "A very soft stroke: it is hardly heard."),
               QT_TRANSLATE_NOOP("EffectsPalette", "soft weak parentheses brackets"),
               "i:ghostNote"},
};
constexpr std::array kCalled{
    Called{SymbolPlayer::Bowed, Symbol::Slide, QT_TRANSLATE_NOOP("EffectsPalette", "Glissando"),
           kCalled0},
    Called{SymbolPlayer::Wind, Symbol::Slide, QT_TRANSLATE_NOOP("EffectsPalette", "Glissando"),
           kCalled0},
    Called{SymbolPlayer::Voice, Symbol::Slide, QT_TRANSLATE_NOOP("EffectsPalette", "Glissando"),
           kCalled0},
    Called{SymbolPlayer::Keys, Symbol::Slide, QT_TRANSLATE_NOOP("EffectsPalette", "Glissando"),
           kCalled1},
    Called{SymbolPlayer::Wind, Symbol::SlideIn, QT_TRANSLATE_NOOP("EffectsPalette", "Slide in"),
           kCalled2},
    Called{SymbolPlayer::Voice, Symbol::SlideIn, QT_TRANSLATE_NOOP("EffectsPalette", "Slide in"),
           kCalled2},
    Called{SymbolPlayer::Wind, Symbol::SlideOut, QT_TRANSLATE_NOOP("EffectsPalette", "Slide out"),
           kCalled3},
    Called{SymbolPlayer::Voice, Symbol::SlideOut, QT_TRANSLATE_NOOP("EffectsPalette", "Slide out"),
           kCalled3},
    Called{SymbolPlayer::Bowed, Symbol::Vibrato, QT_TRANSLATE_NOOP("EffectsPalette", "Vibrato"),
           kCalled4},
    Called{SymbolPlayer::Wind, Symbol::Vibrato, QT_TRANSLATE_NOOP("EffectsPalette", "Vibrato"),
           kCalled4},
    Called{SymbolPlayer::Voice, Symbol::Vibrato, QT_TRANSLATE_NOOP("EffectsPalette", "Vibrato"),
           kCalled4},
    Called{SymbolPlayer::Bowed, Symbol::PickStroke,
           QT_TRANSLATE_NOOP("EffectsPalette", "Bow stroke"), kCalled5},
    Called{SymbolPlayer::Bowed, Symbol::Tremolo, QT_TRANSLATE_NOOP("EffectsPalette", "Bow tremolo"),
           kCalled6},
    Called{SymbolPlayer::Keys, Symbol::Tremolo, QT_TRANSLATE_NOOP("EffectsPalette", "Tremolo"),
           kCalled7},
    Called{SymbolPlayer::Drums, Symbol::Tremolo, QT_TRANSLATE_NOOP("EffectsPalette", "Roll"),
           kCalled8},
    Called{SymbolPlayer::Wind, Symbol::Tremolo,
           QT_TRANSLATE_NOOP("EffectsPalette", "Flutter-tongue"), kCalled9},
    Called{SymbolPlayer::Keys, Symbol::Fingering, QT_TRANSLATE_NOOP("EffectsPalette", "Finger"),
           kCalled10},
    Called{SymbolPlayer::Bowed, Symbol::Fingering, QT_TRANSLATE_NOOP("EffectsPalette", "Fingering"),
           kCalled11},
    Called{SymbolPlayer::Drums, Symbol::Grace, QT_TRANSLATE_NOOP("EffectsPalette", "Flam and drag"),
           kCalled12},
    Called{SymbolPlayer::Drums, Symbol::LetRing, QT_TRANSLATE_NOOP("EffectsPalette", "Let ring"),
           kCalled13},
    Called{SymbolPlayer::Drums, Symbol::Ghost, QT_TRANSLATE_NOOP("EffectsPalette", "Ghost note"),
           kCalled14},
};

// Guitar
constexpr std::array kGuitarJoin{Symbol::Tie,     Symbol::Legato,   Symbol::Slide,
                                 Symbol::SlideIn, Symbol::SlideOut, Symbol::Slur};
constexpr std::array kGuitarPitch{Symbol::Bend, Symbol::Vibrato, Symbol::Whammy};
constexpr std::array kGuitarSound{Symbol::PalmMute, Symbol::DeadNote, Symbol::LetRing,
                                  Symbol::Ghost,    Symbol::Harmonic, Symbol::Wah};
constexpr std::array kGuitarAccent{Symbol::Accent, Symbol::Marcato, Symbol::Staccato,
                                   Symbol::Staccatissimo, Symbol::Tenuto};
constexpr std::array kGuitarPause{Symbol::Fermata, Symbol::Breath, Symbol::Caesura};
constexpr std::array kGuitarVolume{Symbol::Dynamic, Symbol::Crescendo, Symbol::Diminuendo,
                                   Symbol::Fade, Symbol::Stress};
constexpr std::array kGuitarPick{
    Symbol::PickStroke, Symbol::Strum, Symbol::Arpeggio, Symbol::Tremolo, Symbol::Rasgueado,
    Symbol::PickScrape, Symbol::Tap,   Symbol::Slap,     Symbol::Pop,     Symbol::Golpe};
constexpr std::array kGuitarOrnament{Symbol::Grace,        Symbol::Trill, Symbol::Mordent,
                                     Symbol::UpperMordent, Symbol::Turn,  Symbol::InvertedTurn};
constexpr std::array kGuitarNotes{Symbol::Text,   Symbol::Lyrics,    Symbol::Chord,
                                  Symbol::Ottava, Symbol::Fingering, Symbol::Pluck};
constexpr std::array kGuitarMeasure{
    Symbol::Measure,       Symbol::Section,       Symbol::RepeatStart,  Symbol::RepeatEnd,
    Symbol::DoubleBarline, Symbol::Ending,        Symbol::Simile,       Symbol::Sign,
    Symbol::Jump,          Symbol::MeasureBefore, Symbol::MeasureAfter, Symbol::RemoveMeasure,
    Symbol::SystemBreak,   Symbol::PageBreak,     Symbol::KeepWith};
constexpr std::array kGuitarGroups{
    SymbolGroup{"join", QT_TRANSLATE_NOOP("EffectsPalette", "Join"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Joining notes"), kGuitarJoin},
    SymbolGroup{"pitch", QT_TRANSLATE_NOOP("EffectsPalette", "Bend & vibrato"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Bend, vibrato and whammy bar"), kGuitarPitch},
    SymbolGroup{"sound", QT_TRANSLATE_NOOP("EffectsPalette", "Sound"),
                QT_TRANSLATE_NOOP("EffectsPalette", "How the note sounds"), kGuitarSound},
    SymbolGroup{"accent", QT_TRANSLATE_NOOP("EffectsPalette", "Accents"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Accents and length"), kGuitarAccent},
    SymbolGroup{"pause", QT_TRANSLATE_NOOP("EffectsPalette", "Pauses"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Pauses"), kGuitarPause},
    SymbolGroup{"volume", QT_TRANSLATE_NOOP("EffectsPalette", "Volume"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Volume"), kGuitarVolume},
    SymbolGroup{"pick", QT_TRANSLATE_NOOP("EffectsPalette", "Picking"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Picking and strokes"), kGuitarPick},
    SymbolGroup{"ornament", QT_TRANSLATE_NOOP("EffectsPalette", "Ornaments"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Ornaments"), kGuitarOrnament},
    SymbolGroup{"notes", QT_TRANSLATE_NOOP("EffectsPalette", "Annotations"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Annotations"), kGuitarNotes},
    SymbolGroup{"measure", QT_TRANSLATE_NOOP("EffectsPalette", "Measure"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Measure and structure"), kGuitarMeasure},
};
constexpr std::array kGuitarRows{
    "tie legato|slide|slide-in|slide-out|slur|semitone",
    "/bend|vibrato|whammy",
    "bend$|whammy$",
    "/palm-mute dead-note let-ring ghost|harmonic|wah",
    "/accent marcato|staccato staccatissimo tenuto!fermata|breath caesura",
    "/dynamic|crescendo diminuendo",
    "fade|stress",
    "/pick-stroke|strum|arpeggio|tremolo|rasgueado",
    "pick-scrape|tap slap pop|golpe",
    "/grace|trill|mordent upper-mordent|turn inverted-turn",
    "/text lyrics chord|ottava",
    "fingering|pluck",
    "/measure section|repeat-start repeat-end double-barline|ending|simile",
    "sign jump>|measure-before measure-after remove-measure|system-break page-break keep-with"};
constexpr std::array<Symbol, 0> kGuitarRare{};
constexpr std::array kGuitarRecent{Symbol::PalmMute, Symbol::Vibrato, Symbol::Bend,
                                   Symbol::LetRing};

// Bass
constexpr std::array kBassJoin{Symbol::Tie,     Symbol::Legato,   Symbol::Slide,
                               Symbol::SlideIn, Symbol::SlideOut, Symbol::Slur};
constexpr std::array kBassPitch{Symbol::Bend, Symbol::Vibrato};
constexpr std::array kBassPick{Symbol::Tap,        Symbol::Slap,    Symbol::Pop,
                               Symbol::PickStroke, Symbol::Tremolo, Symbol::PickScrape};
constexpr std::array kBassSound{Symbol::PalmMute, Symbol::DeadNote, Symbol::LetRing,
                                Symbol::Ghost,    Symbol::Harmonic, Symbol::Wah};
constexpr std::array kBassAccent{Symbol::Accent, Symbol::Marcato, Symbol::Staccato,
                                 Symbol::Staccatissimo, Symbol::Tenuto};
constexpr std::array kBassPause{Symbol::Fermata, Symbol::Breath, Symbol::Caesura};
constexpr std::array kBassVolume{Symbol::Dynamic, Symbol::Crescendo, Symbol::Diminuendo,
                                 Symbol::Stress};
constexpr std::array kBassOrnament{Symbol::Grace,        Symbol::Trill, Symbol::Mordent,
                                   Symbol::UpperMordent, Symbol::Turn,  Symbol::InvertedTurn};
constexpr std::array kBassNotes{Symbol::Text,   Symbol::Lyrics,    Symbol::Chord,
                                Symbol::Ottava, Symbol::Fingering, Symbol::Pluck};
constexpr std::array kBassMeasure{
    Symbol::Measure,       Symbol::Section,       Symbol::RepeatStart,  Symbol::RepeatEnd,
    Symbol::DoubleBarline, Symbol::Ending,        Symbol::Simile,       Symbol::Sign,
    Symbol::Jump,          Symbol::MeasureBefore, Symbol::MeasureAfter, Symbol::RemoveMeasure,
    Symbol::SystemBreak,   Symbol::PageBreak,     Symbol::KeepWith};
constexpr std::array kBassGroups{
    SymbolGroup{"join", QT_TRANSLATE_NOOP("EffectsPalette", "Join"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Joining notes"), kBassJoin},
    SymbolGroup{"pitch", QT_TRANSLATE_NOOP("EffectsPalette", "Bend & vibrato"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Bend and vibrato"), kBassPitch},
    SymbolGroup{"pick", QT_TRANSLATE_NOOP("EffectsPalette", "Slap & pick"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Slap, pick and fingers"), kBassPick},
    SymbolGroup{"sound", QT_TRANSLATE_NOOP("EffectsPalette", "Sound"),
                QT_TRANSLATE_NOOP("EffectsPalette", "How the note sounds"), kBassSound},
    SymbolGroup{"accent", QT_TRANSLATE_NOOP("EffectsPalette", "Accents"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Accents and length"), kBassAccent},
    SymbolGroup{"pause", QT_TRANSLATE_NOOP("EffectsPalette", "Pauses"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Pauses"), kBassPause},
    SymbolGroup{"volume", QT_TRANSLATE_NOOP("EffectsPalette", "Volume"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Volume"), kBassVolume},
    SymbolGroup{"ornament", QT_TRANSLATE_NOOP("EffectsPalette", "Ornaments"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Ornaments"), kBassOrnament},
    SymbolGroup{"notes", QT_TRANSLATE_NOOP("EffectsPalette", "Annotations"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Annotations"), kBassNotes},
    SymbolGroup{"measure", QT_TRANSLATE_NOOP("EffectsPalette", "Measure"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Measure and structure"), kBassMeasure},
};
constexpr std::array kBassRows{
    "tie legato|slide|slide-in|slide-out|slur|semitone",
    "/bend|vibrato",
    "bend$",
    "/tap slap pop|pick-stroke|tremolo|pick-scrape",
    "/palm-mute dead-note let-ring ghost|harmonic|wah",
    "/accent marcato|staccato staccatissimo tenuto!fermata|breath caesura",
    "/dynamic|crescendo diminuendo",
    "stress",
    "/grace|trill|mordent upper-mordent|turn inverted-turn",
    "/text lyrics chord|ottava",
    "fingering|pluck",
    "/measure section|repeat-start repeat-end double-barline|ending|simile",
    "sign jump>|measure-before measure-after remove-measure|system-break page-break keep-with"};
constexpr std::array<Symbol, 6> kBassRare{Symbol::Whammy,    Symbol::Strum, Symbol::Arpeggio,
                                          Symbol::Rasgueado, Symbol::Golpe, Symbol::Fade};
constexpr std::array kBassRecent{Symbol::Slap, Symbol::Pop, Symbol::Legato, Symbol::PalmMute};

// Keys
constexpr std::array kKeysJoin{Symbol::Tie, Symbol::Slur, Symbol::Slide};
constexpr std::array kKeysSound{Symbol::Pedal, Symbol::Ottava};
constexpr std::array kKeysPick{Symbol::Arpeggio, Symbol::Tremolo};
constexpr std::array kKeysAccent{Symbol::Accent, Symbol::Marcato, Symbol::Staccato,
                                 Symbol::Staccatissimo, Symbol::Tenuto};
constexpr std::array kKeysPause{Symbol::Fermata, Symbol::Breath, Symbol::Caesura};
constexpr std::array kKeysVolume{Symbol::Dynamic, Symbol::Crescendo, Symbol::Diminuendo,
                                 Symbol::Stress};
constexpr std::array kKeysOrnament{Symbol::Grace,        Symbol::Trill, Symbol::Mordent,
                                   Symbol::UpperMordent, Symbol::Turn,  Symbol::InvertedTurn};
constexpr std::array kKeysNotes{Symbol::Text, Symbol::Lyrics, Symbol::Chord, Symbol::Fingering};
constexpr std::array kKeysMeasure{
    Symbol::Measure,       Symbol::Section,       Symbol::RepeatStart,  Symbol::RepeatEnd,
    Symbol::DoubleBarline, Symbol::Ending,        Symbol::Simile,       Symbol::Sign,
    Symbol::Jump,          Symbol::MeasureBefore, Symbol::MeasureAfter, Symbol::RemoveMeasure,
    Symbol::SystemBreak,   Symbol::PageBreak,     Symbol::KeepWith};
constexpr std::array kKeysGroups{
    SymbolGroup{"join", QT_TRANSLATE_NOOP("EffectsPalette", "Join"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Joining notes"), kKeysJoin},
    SymbolGroup{"sound", QT_TRANSLATE_NOOP("EffectsPalette", "Pedal"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Pedal and octave"), kKeysSound},
    SymbolGroup{"pick", QT_TRANSLATE_NOOP("EffectsPalette", "Arpeggio"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Arpeggio and tremolo"), kKeysPick},
    SymbolGroup{"accent", QT_TRANSLATE_NOOP("EffectsPalette", "Accents"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Accents and length"), kKeysAccent},
    SymbolGroup{"pause", QT_TRANSLATE_NOOP("EffectsPalette", "Pauses"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Pauses"), kKeysPause},
    SymbolGroup{"volume", QT_TRANSLATE_NOOP("EffectsPalette", "Volume"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Volume"), kKeysVolume},
    SymbolGroup{"ornament", QT_TRANSLATE_NOOP("EffectsPalette", "Ornaments"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Ornaments"), kKeysOrnament},
    SymbolGroup{"notes", QT_TRANSLATE_NOOP("EffectsPalette", "Annotations"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Annotations"), kKeysNotes},
    SymbolGroup{"measure", QT_TRANSLATE_NOOP("EffectsPalette", "Measure"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Measure and structure"), kKeysMeasure},
};
constexpr std::array kKeysRows{
    "tie|slur|slide|semitone",
    "/pedal|ottava",
    "/arpeggio|tremolo",
    "/accent marcato|staccato staccatissimo tenuto!fermata|breath caesura",
    "/dynamic|crescendo diminuendo",
    "stress",
    "/grace|trill|mordent upper-mordent|turn inverted-turn",
    "/text lyrics chord|fingering",
    "/measure section|repeat-start repeat-end double-barline|ending|simile",
    "sign jump>|measure-before measure-after remove-measure|system-break page-break keep-with"};
constexpr std::array<Symbol, 0> kKeysRare{};
constexpr std::array kKeysRecent{Symbol::Arpeggio, Symbol::Pedal, Symbol::Staccato, Symbol::Trill};

// Bowed
constexpr std::array kBowedJoin{Symbol::Tie, Symbol::Slur, Symbol::Slide};
constexpr std::array kBowedPick{Symbol::PickStroke, Symbol::Pizzicato, Symbol::Tremolo};
constexpr std::array kBowedPitch{Symbol::Vibrato};
constexpr std::array kBowedAccent{Symbol::Accent, Symbol::Marcato, Symbol::Staccato,
                                  Symbol::Staccatissimo, Symbol::Tenuto};
constexpr std::array kBowedPause{Symbol::Fermata, Symbol::Breath, Symbol::Caesura};
constexpr std::array kBowedVolume{Symbol::Dynamic, Symbol::Crescendo, Symbol::Diminuendo,
                                  Symbol::Stress};
constexpr std::array kBowedOrnament{Symbol::Grace,        Symbol::Trill, Symbol::Mordent,
                                    Symbol::UpperMordent, Symbol::Turn,  Symbol::InvertedTurn};
constexpr std::array kBowedNotes{Symbol::Text, Symbol::Ottava, Symbol::Fingering};
constexpr std::array kBowedMeasure{
    Symbol::Measure,       Symbol::Section,       Symbol::RepeatStart,  Symbol::RepeatEnd,
    Symbol::DoubleBarline, Symbol::Ending,        Symbol::Simile,       Symbol::Sign,
    Symbol::Jump,          Symbol::MeasureBefore, Symbol::MeasureAfter, Symbol::RemoveMeasure,
    Symbol::SystemBreak,   Symbol::PageBreak,     Symbol::KeepWith};
constexpr std::array kBowedGroups{
    SymbolGroup{"join", QT_TRANSLATE_NOOP("EffectsPalette", "Join"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Joining notes"), kBowedJoin},
    SymbolGroup{"pick", QT_TRANSLATE_NOOP("EffectsPalette", "Bow"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Bow and pizzicato"), kBowedPick},
    SymbolGroup{"pitch", QT_TRANSLATE_NOOP("EffectsPalette", "Vibrato"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Vibrato"), kBowedPitch},
    SymbolGroup{"accent", QT_TRANSLATE_NOOP("EffectsPalette", "Accents"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Accents and length"), kBowedAccent},
    SymbolGroup{"pause", QT_TRANSLATE_NOOP("EffectsPalette", "Pauses"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Pauses"), kBowedPause},
    SymbolGroup{"volume", QT_TRANSLATE_NOOP("EffectsPalette", "Volume"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Volume"), kBowedVolume},
    SymbolGroup{"ornament", QT_TRANSLATE_NOOP("EffectsPalette", "Ornaments"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Ornaments"), kBowedOrnament},
    SymbolGroup{"notes", QT_TRANSLATE_NOOP("EffectsPalette", "Annotations"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Annotations"), kBowedNotes},
    SymbolGroup{"measure", QT_TRANSLATE_NOOP("EffectsPalette", "Measure"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Measure and structure"), kBowedMeasure},
};
constexpr std::array kBowedRows{
    "tie|slur|slide|semitone",
    "/pick-stroke|pizzicato|tremolo",
    "/vibrato",
    "/accent marcato|staccato staccatissimo tenuto!fermata|breath caesura",
    "/dynamic|crescendo diminuendo",
    "stress",
    "/grace|trill|mordent upper-mordent|turn inverted-turn",
    "/text|ottava|fingering",
    "/measure section|repeat-start repeat-end double-barline|ending|simile",
    "sign jump>|measure-before measure-after remove-measure|system-break page-break keep-with"};
constexpr std::array<Symbol, 0> kBowedRare{};
constexpr std::array kBowedRecent{Symbol::PickStroke, Symbol::Pizzicato, Symbol::Vibrato,
                                  Symbol::Slur};

// Wind
constexpr std::array kWindJoin{Symbol::Tie, Symbol::Slur, Symbol::Slide, Symbol::SlideIn,
                               Symbol::SlideOut};
constexpr std::array kWindPitch{Symbol::Vibrato, Symbol::Tremolo};
constexpr std::array kWindAccent{Symbol::Accent, Symbol::Marcato, Symbol::Staccato,
                                 Symbol::Staccatissimo, Symbol::Tenuto};
constexpr std::array kWindPause{Symbol::Breath, Symbol::Caesura, Symbol::Fermata};
constexpr std::array kWindVolume{Symbol::Dynamic, Symbol::Crescendo, Symbol::Diminuendo,
                                 Symbol::Stress};
constexpr std::array kWindOrnament{Symbol::Grace,        Symbol::Trill, Symbol::Mordent,
                                   Symbol::UpperMordent, Symbol::Turn,  Symbol::InvertedTurn};
constexpr std::array kWindNotes{Symbol::Text, Symbol::Chord, Symbol::Ottava};
constexpr std::array kWindMeasure{
    Symbol::Measure,       Symbol::Section,       Symbol::RepeatStart,  Symbol::RepeatEnd,
    Symbol::DoubleBarline, Symbol::Ending,        Symbol::Simile,       Symbol::Sign,
    Symbol::Jump,          Symbol::MeasureBefore, Symbol::MeasureAfter, Symbol::RemoveMeasure,
    Symbol::SystemBreak,   Symbol::PageBreak,     Symbol::KeepWith};
constexpr std::array kWindGroups{
    SymbolGroup{"join", QT_TRANSLATE_NOOP("EffectsPalette", "Join"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Joining and sliding"), kWindJoin},
    SymbolGroup{"pitch", QT_TRANSLATE_NOOP("EffectsPalette", "Vibrato"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Vibrato and flutter-tongue"), kWindPitch},
    SymbolGroup{"accent", QT_TRANSLATE_NOOP("EffectsPalette", "Accents"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Accents and length"), kWindAccent},
    SymbolGroup{"pause", QT_TRANSLATE_NOOP("EffectsPalette", "Breathing"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Breathing and pauses"), kWindPause},
    SymbolGroup{"volume", QT_TRANSLATE_NOOP("EffectsPalette", "Volume"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Volume"), kWindVolume},
    SymbolGroup{"ornament", QT_TRANSLATE_NOOP("EffectsPalette", "Ornaments"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Ornaments"), kWindOrnament},
    SymbolGroup{"notes", QT_TRANSLATE_NOOP("EffectsPalette", "Annotations"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Annotations"), kWindNotes},
    SymbolGroup{"measure", QT_TRANSLATE_NOOP("EffectsPalette", "Measure"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Measure and structure"), kWindMeasure},
};
constexpr std::array kWindRows{
    "tie|slur|slide|slide-in|slide-out|semitone",
    "/vibrato|tremolo",
    "/accent marcato|staccato staccatissimo tenuto!breath caesura|fermata",
    "/dynamic|crescendo diminuendo",
    "stress",
    "/grace|trill|mordent upper-mordent|turn inverted-turn",
    "/text chord|ottava",
    "/measure section|repeat-start repeat-end double-barline|ending|simile",
    "sign jump>|measure-before measure-after remove-measure|system-break page-break keep-with"};
constexpr std::array<Symbol, 0> kWindRare{};
constexpr std::array kWindRecent{Symbol::Slur, Symbol::Vibrato, Symbol::Breath, Symbol::SlideOut};

// Voice
constexpr std::array kVoiceJoin{Symbol::Tie, Symbol::Slur, Symbol::Slide, Symbol::SlideIn,
                                Symbol::SlideOut};
constexpr std::array kVoicePitch{Symbol::Vibrato};
constexpr std::array kVoiceAccent{Symbol::Accent, Symbol::Marcato, Symbol::Staccato,
                                  Symbol::Staccatissimo, Symbol::Tenuto};
constexpr std::array kVoicePause{Symbol::Breath, Symbol::Caesura, Symbol::Fermata};
constexpr std::array kVoiceVolume{Symbol::Dynamic, Symbol::Crescendo, Symbol::Diminuendo,
                                  Symbol::Stress};
constexpr std::array kVoiceOrnament{Symbol::Grace,        Symbol::Trill, Symbol::Mordent,
                                    Symbol::UpperMordent, Symbol::Turn,  Symbol::InvertedTurn};
constexpr std::array kVoiceNotes{Symbol::Lyrics, Symbol::Text, Symbol::Chord};
constexpr std::array kVoiceMeasure{
    Symbol::Measure,       Symbol::Section,       Symbol::RepeatStart,  Symbol::RepeatEnd,
    Symbol::DoubleBarline, Symbol::Ending,        Symbol::Simile,       Symbol::Sign,
    Symbol::Jump,          Symbol::MeasureBefore, Symbol::MeasureAfter, Symbol::RemoveMeasure,
    Symbol::SystemBreak,   Symbol::PageBreak,     Symbol::KeepWith};
constexpr std::array kVoiceGroups{
    SymbolGroup{"join", QT_TRANSLATE_NOOP("EffectsPalette", "Join"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Joining and sliding"), kVoiceJoin},
    SymbolGroup{"pitch", QT_TRANSLATE_NOOP("EffectsPalette", "Vibrato"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Vibrato"), kVoicePitch},
    SymbolGroup{"accent", QT_TRANSLATE_NOOP("EffectsPalette", "Accents"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Accents and length"), kVoiceAccent},
    SymbolGroup{"pause", QT_TRANSLATE_NOOP("EffectsPalette", "Breathing"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Breathing and pauses"), kVoicePause},
    SymbolGroup{"volume", QT_TRANSLATE_NOOP("EffectsPalette", "Volume"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Volume"), kVoiceVolume},
    SymbolGroup{"ornament", QT_TRANSLATE_NOOP("EffectsPalette", "Ornaments"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Ornaments"), kVoiceOrnament},
    SymbolGroup{"notes", QT_TRANSLATE_NOOP("EffectsPalette", "Lyrics"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Lyrics and text"), kVoiceNotes},
    SymbolGroup{"measure", QT_TRANSLATE_NOOP("EffectsPalette", "Measure"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Measure and structure"), kVoiceMeasure},
};
constexpr std::array kVoiceRows{
    "tie|slur|slide|slide-in|slide-out|semitone",
    "/vibrato",
    "/accent marcato|staccato staccatissimo tenuto!breath caesura|fermata",
    "/dynamic|crescendo diminuendo",
    "stress",
    "/grace|trill|mordent upper-mordent|turn inverted-turn",
    "/lyrics text chord",
    "/measure section|repeat-start repeat-end double-barline|ending|simile",
    "sign jump>|measure-before measure-after remove-measure|system-break page-break keep-with"};
constexpr std::array<Symbol, 0> kVoiceRare{};
constexpr std::array kVoiceRecent{Symbol::Breath, Symbol::Slide, Symbol::Vibrato, Symbol::SlideIn};

// Drums
constexpr std::array kDrumsPick{Symbol::HiHat, Symbol::Snare, Symbol::Cymbal, Symbol::Sticking};
constexpr std::array kDrumsOrnament{Symbol::Grace, Symbol::Tremolo};
constexpr std::array kDrumsAccent{Symbol::Accent, Symbol::Marcato, Symbol::Ghost};
constexpr std::array kDrumsSound{Symbol::LetRing};
constexpr std::array kDrumsPause{Symbol::Fermata, Symbol::Breath, Symbol::Caesura};
constexpr std::array kDrumsVolume{Symbol::Dynamic, Symbol::Crescendo, Symbol::Diminuendo,
                                  Symbol::Stress};
constexpr std::array kDrumsNotes{Symbol::Text};
constexpr std::array kDrumsMeasure{
    Symbol::Measure,       Symbol::Section,       Symbol::RepeatStart,  Symbol::RepeatEnd,
    Symbol::DoubleBarline, Symbol::Ending,        Symbol::Simile,       Symbol::Sign,
    Symbol::Jump,          Symbol::MeasureBefore, Symbol::MeasureAfter, Symbol::RemoveMeasure,
    Symbol::SystemBreak,   Symbol::PageBreak,     Symbol::KeepWith};
constexpr std::array kDrumsGroups{
    SymbolGroup{"pick", QT_TRANSLATE_NOOP("EffectsPalette", "Strokes"),
                QT_TRANSLATE_NOOP("EffectsPalette", "How you strike"), kDrumsPick},
    SymbolGroup{"ornament", QT_TRANSLATE_NOOP("EffectsPalette", "Flam & roll"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Flams and rolls"), kDrumsOrnament},
    SymbolGroup{"accent", QT_TRANSLATE_NOOP("EffectsPalette", "Force"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Accent and ghost note"), kDrumsAccent},
    SymbolGroup{"sound", QT_TRANSLATE_NOOP("EffectsPalette", "Ring"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Let ring"), kDrumsSound},
    SymbolGroup{"pause", QT_TRANSLATE_NOOP("EffectsPalette", "Pauses"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Pauses"), kDrumsPause},
    SymbolGroup{"volume", QT_TRANSLATE_NOOP("EffectsPalette", "Volume"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Volume"), kDrumsVolume},
    SymbolGroup{"notes", QT_TRANSLATE_NOOP("EffectsPalette", "Text"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Text"), kDrumsNotes},
    SymbolGroup{"measure", QT_TRANSLATE_NOOP("EffectsPalette", "Measure"),
                QT_TRANSLATE_NOOP("EffectsPalette", "Measure and structure"), kDrumsMeasure},
};
constexpr std::array kDrumsRows{
    "hi-hat|snare|cymbal|sticking",
    "/grace|tremolo",
    "/accent marcato ghost!let-ring",
    "/fermata|breath caesura",
    "/dynamic|crescendo diminuendo",
    "stress",
    "/text",
    "/measure section|repeat-start repeat-end double-barline|ending|simile",
    "sign jump>|measure-before measure-after remove-measure|system-break page-break keep-with"};
constexpr std::array<Symbol, 4> kDrumsRare{Symbol::Staccato, Symbol::Staccatissimo, Symbol::Tenuto,
                                           Symbol::Tie};
constexpr std::array kDrumsRecent{Symbol::Ghost, Symbol::Grace, Symbol::Tremolo, Symbol::HiHat};

// In the order of SymbolPlayer.
constexpr std::array kSets{
    SymbolSet{
        .groups = kGuitarGroups, .rows = kGuitarRows, .rare = kGuitarRare, .recent = kGuitarRecent},
    SymbolSet{.groups = kBassGroups, .rows = kBassRows, .rare = kBassRare, .recent = kBassRecent},
    SymbolSet{.groups = kKeysGroups, .rows = kKeysRows, .rare = kKeysRare, .recent = kKeysRecent},
    SymbolSet{
        .groups = kBowedGroups, .rows = kBowedRows, .rare = kBowedRare, .recent = kBowedRecent},
    SymbolSet{.groups = kWindGroups, .rows = kWindRows, .rare = kWindRare, .recent = kWindRecent},
    SymbolSet{
        .groups = kVoiceGroups, .rows = kVoiceRows, .rare = kVoiceRare, .recent = kVoiceRecent},
    SymbolSet{
        .groups = kDrumsGroups, .rows = kDrumsRows, .rare = kDrumsRare, .recent = kDrumsRecent},
};

} // namespace ghostnote::app
