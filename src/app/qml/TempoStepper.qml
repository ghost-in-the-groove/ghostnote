// SPDX-License-Identifier: AGPL-3.0-or-later
// A tempo to step or type, with the decimal it may have: 97.5 shows as 97.5,
// and a step moves it by a whole beat a minute.
import QtQuick
import Ghostnote.App

Stepper {
    id: root

    /// The tempo shown, in beats per minute.
    required property real bpm
    /// What the number is written in, "%1" standing for it.
    property string pattern: "%1"

    /// The player gave it another tempo.
    signal bpmModified(real bpm)

    // In tenths of a beat a minute.
    from: 100
    to: 9990
    stepSize: 10
    value: Math.round(root.bpm * 10)
    validator: DoubleValidator {
        locale: root.locale.name
        bottom: root.from / 10
        top: root.to / 10
        decimals: 1
        notation: DoubleValidator.StandardNotation
    }
    textFromValue: (value, locale) => root.pattern.arg(value % 10 === 0 ? value / 10 : Number(value / 10).toLocaleString(locale, "f", 1))
    valueFromText: (text, locale) => {
        const typed = Number(text.replace(/[^0-9.,]/g, "").replace(",", "."));
        return typed > 0 ? Math.round(typed * 10) : root.value;
    }
    onValueModified: root.bpmModified(root.value / 10)
}
