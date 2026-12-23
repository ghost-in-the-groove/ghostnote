// SPDX-License-Identifier: AGPL-3.0-or-later
// What the drawings a track may have are called (ADR-0474), for whoever
// chooses one by name.
pragma Singleton
import QtQuick

QtObject {
    /// What the drawing `key` is called among others: `automatic` is the one the
    /// instrument has by itself, `index` its place, for one without a name.
    function label(automatic: string, key: string, index: int): string {
        if (key === automatic)
            return qsTr("Automatic");
        switch (key) {
        case "guitar_duo": return qsTr("Two guitars");
        case "guitar_twin_neck": return qsTr("Double neck");
        case "bass_full": return qsTr("Full bass");
        case "acoustic_guitar_electro": return qsTr("Electro-acoustic");
        case "acoustic_guitar_parlor": return qsTr("Parlor");
        case "acoustic_guitar_small": return qsTr("Small acoustic");
        case "acoustic_guitar_classical": return qsTr("Classical guitar");
        case "ukulele_body": return qsTr("Ukulele body");
        case "drum_kit_compact": return qsTr("Compact drum kit");
        case "drum_kit_electronic": return qsTr("Electronic drum kit");
        case "cymbal_hihat_closed": return qsTr("Closed hi-hat");
        case "cymbal_hihat_stand": return qsTr("Hi-hat stand");
        case "cymbal_ride": return qsTr("Ride cymbal");
        case "tom_rack": return qsTr("Rack tom");
        case "tom_octagonal_stand": return qsTr("Octagonal tom");
        case "piano_grand_side": return qsTr("Grand piano, side view");
        case "piano_keys": return qsTr("Piano keys");
        case "piano_upright": return qsTr("Upright piano");
        case "synth_modular": return qsTr("Modular synthesizer");
        case "synth_workstation": return qsTr("Workstation");
        case "midi_keyboard": return qsTr("MIDI keyboard");
        case "mic_condenser": return qsTr("Condenser microphone");
        case "mic_vintage": return qsTr("Vintage microphone");
        case "mic_dynamic_pill": return qsTr("Dynamic microphone");
        case "mic_boom": return qsTr("Microphone stand");
        case "singer_female": return qsTr("Female singer");
        case "singer_male": return qsTr("Male singer");
        case "violin_labeled": return qsTr("Violin with label");
        case "violin_upright": return qsTr("Upright violin");
        case "violin_wide_labeled": return qsTr("Wide violin with label");
        case "viola_wide_labeled": return qsTr("Wide viola with label");
        case "brass_section_sax_trombone": return qsTr("Saxophone and trombone");
        case "flute_transverse": return qsTr("Transverse flute");
        case "guitar_headstock_acoustic_3x3": return qsTr("Acoustic headstock · 3+3");
        case "guitar_headstock_7_curved": return qsTr("Curved headstock · 7");
        case "guitar_headstock_8_inline": return qsTr("Inline headstock · 8");
        case "guitar_headstock_reverse_6": return qsTr("Reverse headstock · 6");
        case "guitar_headstock_pointy_6_inline": return qsTr("Pointed headstock · 6");
        case "guitar_headstock_sharp_6_inline": return qsTr("Angular headstock · 6");
        case "guitar_headstock_strat_6_inline": return qsTr("Strat headstock · 6");
        case "guitar_headstock_tele_6_inline": return qsTr("Tele headstock · 6");
        case "bass_headstock_5_reverse": return qsTr("Reverse headstock · 5");
        case "bass_headstock_2x2_angled": return qsTr("Angled headstock · 2+2");
        case "bass_headstock_2x2_modern": return qsTr("Modern headstock · 2+2");
        case "bass_headstock_2x2_wide": return qsTr("Wide headstock · 2+2");
        case "bass_headstock_4_inline": return qsTr("Inline headstock · 4");
        case "bass_body_modern_5": return qsTr("Modern bass · 5");
        case "acoustic_guitar_12_string": return qsTr("Acoustic guitar · 12");
        case "guitar_headstock_12_string_slotted": return qsTr("Slotted headstock · 12");
        case "bouzouki": return qsTr("Bouzouki");
        case "balalaika": return qsTr("Balalaika");
        case "bugle": return qsTr("Bugle");
        case "flute_keyed": return qsTr("Keyed flute");
        }
        const model = key.replace(/^(guitar|bass)_(body_|headstock_|full_)?/, "")
                         .replace(/^silhouette_/, "").replace(/_/g, " ")
                         .replace(/\b\w/g, c => c.toUpperCase())
                         .replace(/^Sg$/, "SG").replace(/^Prs/, "PRS").replace(/^Es335$/, "ES-335");
        if (key.includes("_body_silhouette_"))
            return qsTr("Silhouette · %1").arg(model);
        if (key.includes("_body_"))
            return qsTr("Body · %1").arg(model);
        if (key.includes("_headstock_"))
            return qsTr("Headstock · %1").arg(model);
        if (key.startsWith("guitar_full_"))
            return qsTr("Full guitar · %1").arg(model);
        return qsTr("Icon %1").arg(index);
    }
}
