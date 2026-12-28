// SPDX-License-Identifier: AGPL-3.0-or-later
.pragma library

/// `text` as the boxes that filter a list compare it, what is typed and what
/// is looked in alike: capitals, accents and spaces round it say nothing.
function plain(text) {
    return String(text).trim().toLowerCase().normalize("NFD").replace(/[\u0300-\u036f]/g, "");
}
