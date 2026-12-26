// SPDX-License-Identifier: AGPL-3.0-or-later
.pragma library
// The search of Settings (ADR-0490). An option scores by the best match of each
// word typed, and every word has to match: a whole word counts more than a
// beginning, that more than a word mistyped and that more than a piece of one,
// and a match in the title counts more than one in the explanation. Accents
// and capitals make no difference.

const FIELDS = [["title", 10], ["value", 8], ["keys", 7], ["synonyms", 6], ["section", 4], ["text", 2]];
// Words that say nothing of the option looked for, in both languages.
const EMPTY = new Set(("de del la el los las un una unos unas en a al y o que con por para mi me se lo como cuando "
    + "quiero poner cambiar activar desactivar quitar ajustar opcion opciones configurar hacer mas "
    + "the an of to in on and or my i want set change turn make option options with for").split(" "));
// Under this share of the best one's score, an option is left out.
const LEAST = 0.34;
const WORD = /[^a-z0-9%]+/;

function wordsOf(text) {
    return String(text).toLowerCase().normalize("NFD").replace(/[\u0300-\u036f]/g, "").split(WORD).filter(Boolean);
}

/// Whether `a` becomes `b` with at most `most` letters added, taken away,
/// changed or swapped with the next one.
function near(a, b, most) {
    if (Math.abs(a.length - b.length) > most)
        return false;
    let before = [], last = Array.from({ length: b.length + 1 }, (_, i) => i);
    for (let i = 1; i <= a.length; ++i) {
        const row = [i];
        let least = i;
        for (let j = 1; j <= b.length; ++j) {
            row[j] = Math.min(last[j] + 1, row[j - 1] + 1, last[j - 1] + (a[i - 1] !== b[j - 1] ? 1 : 0));
            if (i > 1 && j > 1 && a[i - 1] === b[j - 2] && a[i - 2] === b[j - 1])
                row[j] = Math.min(row[j], before[j - 2] + 1);
            least = Math.min(least, row[j]);
        }
        if (least > most)
            return false;
        before = last;
        last = row;
    }
    return last[b.length] <= most;
}

function singular(word) {
    return word.length > 4 ? word.replace(/(es|s)$/, "") : word;
}

/// How well `typed` matches `word`, 0 to 1.
function match(typed, word) {
    if (word === typed || singular(word) === singular(typed))
        return 1;
    if (typed.length > 1 && word.startsWith(typed))
        return 0.8;
    if (typed.length >= 4 && word.length >= 4 && word[0] === typed[0] && near(typed, word, typed.length >= 8 ? 2 : 1))
        return 0.55;
    if (typed.length >= 4 && word.includes(typed))
        return 0.4;
    return 0;
}

// What each word typed is worth in each word read, by both: the options share
// most of their words. Forgotten as the index is made again. Objects, as QML's
// Map looks through all it holds.
let worth = Object.create(null);

function best(typed, words) {
    const known = worth[typed] ?? (worth[typed] = Object.create(null));
    let most = 0;
    for (let i = 0; i < words.length && most < 1; ++i) {
        const word = words[i];
        most = Math.max(most, known[word] ?? (known[word] = match(typed, word)));
    }
    return most;
}

/// What the search reads of the options: `options` are {id, title, choices
/// ({value, name, about}), keys, keywords, section, text}, `elsewhere` {title,
/// place, keywords}.
function indexOf(options, elsewhere) {
    worth = Object.create(null);
    return {
        options: options.map(option => ({
            option: option,
            title: wordsOf(option.title),
            choices: option.choices.map(choice => wordsOf(choice.name)),
            value: wordsOf(option.choices.map(choice => choice.name).join(" ")),
            keys: wordsOf(option.keys),
            synonyms: wordsOf(option.keywords),
            section: wordsOf(option.section),
            text: wordsOf(option.text + " " + option.choices.map(choice => choice.about).join(" "))
        })),
        elsewhere: elsewhere.map(item => ({ item: item, words: wordsOf(item.title + " " + item.keywords) }))
    };
}

/// The options `text` finds, the best first: null for no words, else
/// `found` ({id, choice}: the choice named by the text, or null), `partial`
/// (nothing has every word, these have the most), `elsewhere` and `words`.
function search(index, text) {
    const all = wordsOf(text);
    const telling = all.filter(word => !EMPTY.has(word));
    const words = telling.length > 0 ? telling : all;
    if (words.length === 0)
        return null;
    const scored = index.options.map(entry => {
        let score = 0, hits = 0;
        for (const word of words) {
            let most = 0;
            for (const [field, weight] of FIELDS) {
                if (weight > most) // the rest count less
                    most = Math.max(most, weight * best(word, entry[field]));
            }
            score += most;
            hits += most > 0 ? 1 : 0;
        }
        // A choice named whole ("sepia") is offered at once. "Like the system"
        // does not answer to "system".
        const named = entry.choices.findIndex(name => name.length > 0 && !/^(como|like|as)$/.test(name[0])
                                              && words.every(word => best(word, name) >= 0.55));
        score += (named >= 0 ? 3 : 0) + (match(words[0], entry.title[0] ?? "") > 0 ? 1 : 0);
        return { id: entry.option.id, choice: named >= 0 ? entry.option.choices[named] : null, hits: hits, score: score };
    });
    let most = words.length;
    let found = scored.filter(result => result.hits === most);
    const partial = found.length === 0 && words.length > 1;
    if (partial) {
        most = Math.max(...scored.map(result => result.hits));
        found = most > 0 ? scored.filter(result => result.hits === most) : [];
    }
    found.sort((a, b) => b.score - a.score);
    const top = found.length > 0 ? found[0].score : 0;
    return {
        found: found.filter(result => result.score >= top * LEAST),
        partial: partial && found.length > 0,
        elsewhere: index.elsewhere.filter(entry => words.every(word => best(word, entry.words) >= 0.55))
                        .map(entry => entry.item),
        words: words
    };
}

/// `text` as it goes in styled or rich text.
function safe(text) {
    return String(text).replace(/&/g, "&amp;").replace(/</g, "&lt;");
}

/// `text` as rich text, what matches `words` over `colour`.
function marked(text, words, colour) {
    return String(text).split(/([^0-9A-Za-z\u00c0-\u024f%]+)/).map(piece => {
        const own = wordsOf(piece);
        return own.length > 0 && words.some(word => best(word, own) >= 0.55)
            ? "<span style=\"background-color:" + colour + "\">" + safe(piece) + "</span>" : safe(piece);
    }).join("");
}
