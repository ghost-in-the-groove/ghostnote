// SPDX-License-Identifier: AGPL-3.0-or-later
#include "command_search.hpp"

#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/tempo.hpp>

#include <QChar>
#include <QRegularExpression>
#include <QSettings>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>

namespace ghostnote::app {

namespace {

const QString kKey = QStringLiteral("recentCommands");

// What each way of matching a word typed is worth, best first.
constexpr int kWholeWord = 100;
constexpr int kWordStart = 80;
constexpr int kInitials = 70;
constexpr int kInsideWord = 50;
constexpr int kLettersInOrder = 40;

// How much a match counts by where it is, in hundredths: the name most.
constexpr int kInName = 100;
constexpr int kInWords = 75;
constexpr int kInGroup = 60;

// At most this much for a name that what was typed covers whole.
constexpr int kCoverage = 20;
// For each place a recent command is ahead of the last one kept.
constexpr int kRecency = 3;

// A word typed that a field does not hold.
constexpr int kNotFound = std::numeric_limits<int>::min();

// How many texts searched the palette keeps while they grow.
constexpr std::size_t kSteps = 32;

// One bit for each character a folded text can hold: a to z and 0 to 9 have
// their own, any other shares one of the rest. A word typed with a bit that a
// field lacks cannot be found in it.
constexpr std::uint64_t bitOf(char16_t c) {
    if (c >= u'a' && c <= u'z') {
        return std::uint64_t{1} << (c - u'a');
    }
    if (c >= u'0' && c <= u'9') {
        return std::uint64_t{1} << (26 + (c - u'0'));
    }
    return std::uint64_t{1} << (36 + c % 28);
}

std::uint64_t bitsOf(QStringView folded) {
    std::uint64_t bits = 0;
    for (const QChar c : folded) {
        if (c != u' ') {
            bits |= bitOf(c.unicode());
        }
    }
    return bits;
}

// Where the words of a folded text start, and how long each is.
struct Word {
    qsizetype start = 0;
    qsizetype length = 0;
};

std::vector<Word> wordsOf(QStringView folded) {
    std::vector<Word> words;
    qsizetype at = 0;
    while (at < folded.size()) {
        if (folded[at] == u' ') {
            ++at;
            continue;
        }
        const qsizetype start = at;
        while (at < folded.size() && folded[at] != u' ') {
            ++at;
        }
        words.push_back({.start = start, .length = at - start});
    }
    return words;
}

// A field of a command, folded, with its words and the characters it holds.
struct Field {
    QString folded;
    std::vector<Word> words;
    std::uint64_t bits = 0;
};

Field fieldOf(const QString& text) {
    Field field{.folded = foldForSearch(text), .words = {}, .bits = 0};
    field.words = wordsOf(field.folded);
    field.bits = bitsOf(field.folded);
    return field;
}

// A word typed.
struct Token {
    QStringView text;
    std::uint64_t bits = 0;
};

using Tokens = std::vector<Token>;

Tokens tokensOf(QStringView folded) {
    Tokens tokens;
    for (const Word& word : wordsOf(folded)) {
        const QStringView text = folded.sliced(word.start, word.length);
        tokens.push_back({.text = text, .bits = bitsOf(text)});
    }
    return tokens;
}

// The positions of a name that what was typed matched, a bit each: what
// counts how much of the name it covers, with no list made. A name of up to
// 256 characters needs nothing from the heap.
class NameMarks {
public:
    void set(qsizetype at) {
        word(static_cast<std::size_t>(at / 64)) |= std::uint64_t{1} << (at % 64);
    }

    void setRun(qsizetype start, qsizetype length) {
        for (qsizetype i = 0; i < length; ++i) {
            set(start + i);
        }
    }

    [[nodiscard]] qsizetype size() const {
        qsizetype marked = 0;
        for (std::size_t at = 0; at < words(); ++at) {
            marked += std::popcount(word(at));
        }
        return marked;
    }

    [[nodiscard]] QList<qsizetype> positions() const {
        QList<qsizetype> list;
        list.reserve(size());
        for (std::size_t at = 0; at < words(); ++at) {
            std::uint64_t bits = word(at);
            while (bits != 0) {
                list.append(static_cast<qsizetype>(at * 64) + std::countr_zero(bits));
                bits &= bits - 1;
            }
        }
        return list;
    }

private:
    [[nodiscard]] std::size_t words() const { return first_.size() + more_.size(); }

    [[nodiscard]] std::uint64_t word(std::size_t at) const {
        return at < first_.size() ? first_[at] : more_[at - first_.size()];
    }

    std::uint64_t& word(std::size_t at) {
        if (at < first_.size()) {
            return first_[at];
        }
        const std::size_t extra = at - first_.size();
        if (more_.size() <= extra) {
            more_.resize(extra + 1, 0);
        }
        return more_[extra];
    }

    std::array<std::uint64_t, 4> first_{};
    std::vector<std::uint64_t> more_;
};

// How a word typed was found in a field, and what it was worth: enough to
// mark its letters again without keeping them.
enum class Way : std::uint8_t { Word, Initials, Inside, InOrder };

struct Hit {
    int score = kNotFound;
    Way way = Way::Word;
    // Where: the start of the run for Word and Inside, the word the letters
    // in order start from for InOrder.
    qsizetype at = 0;
};

bool startsWord(const Field& field, qsizetype at) {
    return field.folded[at] != u' ' && (at == 0 || field.folded[at - 1] == u' ');
}

// The best way `token` is found in the field: a word or the start of one,
// the earlier the better; the initials of words in order, as few skipped as
// can be; inside a word; its letters in order from a word's start.
Hit findToken(QStringView token, const Field& field) {
    Hit best;
    const auto offer = [&best](int score, Way way, qsizetype at) {
        if (score > best.score) {
            best = {.score = score, .way = way, .at = at};
        }
    };
    const QStringView folded(field.folded);
    const qsizetype length = token.size();
    const auto words = static_cast<qsizetype>(field.words.size());
    for (qsizetype w = 0; w < words; ++w) {
        const Word& word = field.words[static_cast<std::size_t>(w)];
        if (!folded.sliced(word.start, word.length).startsWith(token)) {
            continue;
        }
        const int place = w == 0 ? 5 : -static_cast<int>(std::min<qsizetype>(w, 10));
        offer((word.length == length ? kWholeWord : kWordStart) + place, Way::Word, word.start);
    }
    if (length >= 2) {
        qsizetype taken = 0;
        int skipped = 0;
        for (const Word& word : field.words) {
            if (taken == length) {
                break;
            }
            if (folded[word.start] == token[taken]) {
                ++taken;
            } else if (taken > 0) {
                ++skipped;
            }
        }
        if (taken == length) {
            offer(kInitials - 5 * skipped, Way::Initials, 0);
        }
    }
    if (const qsizetype at = folded.indexOf(token); at >= 0) {
        offer(kInsideWord - static_cast<int>(std::min<qsizetype>(at / 4, 10)), Way::Inside, at);
    }
    if (length < 2) {
        return best;
    }
    for (qsizetype w = 0; w < words; ++w) {
        const Word& word = field.words[static_cast<std::size_t>(w)];
        if (folded[word.start] != token.front()) {
            continue;
        }
        int atWordStart = 1;
        int gaps = 0;
        qsizetype at = word.start + 1;
        qsizetype last = word.start;
        for (qsizetype i = 1; i < length && at >= 0; ++i) {
            const qsizetype found = folded.indexOf(token[i], at);
            if (found < 0) {
                at = -1;
                break;
            }
            if (found > at) {
                ++gaps;
            }
            if (startsWord(field, found)) {
                ++atWordStart;
            }
            last = found;
            at = found + 1;
        }
        if (at < 0) {
            // Letters missing after this word are missing after every later
            // one too.
            break;
        }
        const auto spread = static_cast<int>(last - word.start + 1 - length);
        offer(std::max(1, kLettersInOrder + 3 * atWordStart - 2 * gaps - spread / 4), Way::InOrder,
              w);
    }
    return best;
}

// The letters of the field that `hit` found `token` at.
void markToken(QStringView token, const Field& field, const Hit& hit, NameMarks& marks) {
    const QStringView folded(field.folded);
    switch (hit.way) {
    case Way::Word:
    case Way::Inside:
        marks.setRun(hit.at, token.size());
        return;
    case Way::Initials: {
        qsizetype taken = 0;
        for (const Word& word : field.words) {
            if (taken == token.size()) {
                break;
            }
            if (folded[word.start] == token[taken]) {
                marks.set(word.start);
                ++taken;
            }
        }
        return;
    }
    case Way::InOrder: {
        qsizetype at = field.words[static_cast<std::size_t>(hit.at)].start;
        marks.set(at);
        for (qsizetype i = 1; i < token.size(); ++i) {
            at = folded.indexOf(token[i], at + 1);
            marks.set(at);
        }
        return;
    }
    }
}

} // namespace

QString foldForSearch(QStringView text) {
    QString folded(text.size(), Qt::Uninitialized);
    QChar* out = folded.data();
    for (const QChar c : text) {
        const char16_t code = c.unicode();
        if (code < 0x80) {
            // What most names are made of, without asking Unicode.
            if (code >= u'A' && code <= u'Z') {
                *out = QChar(static_cast<char16_t>(code - u'A' + u'a'));
            } else if ((code >= u'a' && code <= u'z') || (code >= u'0' && code <= u'9')) {
                *out = c;
            } else {
                *out = QChar(u' ');
            }
        } else {
            QChar base = c;
            if (c.decompositionTag() == QChar::Canonical) {
                base = c.decomposition().front();
            }
            base = base.toCaseFolded();
            *out = base.isLetterOrNumber() ? base : QChar(u' ');
        }
        ++out;
    }
    return folded;
}

struct CommandIndex::Entry {
    QString id;
    Field name;
    Field words;
    Field group;
    // Every character the three fields hold.
    std::uint64_t bits = 0;
    // Where it stands among the commands used last, or -1.
    qsizetype recentPlace = -1;
    int recency = 0;
    bool enabled = true;
};

namespace {

// The score of `entry` for the words typed, or kNotFound when one of them is
// found in none of its fields; what they matched of its name into `marks`.
int scoreOf(std::span<const Token> tokens, const CommandIndex::Entry& entry, NameMarks& marks) {
    int total = 0;
    const std::array<std::pair<const Field*, int>, 3> fields{
        {{&entry.name, kInName}, {&entry.words, kInWords}, {&entry.group, kInGroup}}};
    for (const Token& token : tokens) {
        if ((token.bits & ~entry.bits) != 0) {
            return kNotFound;
        }
        int best = kNotFound;
        Hit bestHit;
        bool inName = false;
        for (const auto& [field, weight] : fields) {
            if ((token.bits & ~field->bits) != 0) {
                continue;
            }
            const Hit hit = findToken(token.text, *field);
            if (hit.score == kNotFound) {
                continue;
            }
            // Found is found, however far: what a longer word finds, its
            // start finds too, which lets a growing text search less.
            const int score = std::max(1, hit.score * weight / 100);
            if (score > best) {
                best = score;
                bestHit = hit;
                inName = field == &entry.name;
            }
        }
        if (best == kNotFound) {
            return kNotFound;
        }
        total += best;
        if (inName) {
            markToken(token.text, entry.name, bestHit, marks);
        }
    }
    if (const qsizetype length = entry.name.folded.size(); length > 0) {
        total += static_cast<int>(kCoverage * marks.size() / length);
    }
    return total + entry.recency;
}

} // namespace

CommandIndex::CommandIndex() = default;
CommandIndex::CommandIndex(CommandIndex&& other) noexcept = default;
CommandIndex& CommandIndex::operator=(CommandIndex&& other) noexcept = default;
CommandIndex::~CommandIndex() = default;

CommandIndex::CommandIndex(std::span<const PaletteCommand> commands, const QStringList& recent) {
    entries_.reserve(commands.size());
    for (const PaletteCommand& command : commands) {
        Entry entry{.id = command.id,
                    .name = fieldOf(command.name),
                    .words = fieldOf(command.words),
                    .group = fieldOf(command.group),
                    .bits = 0,
                    .recentPlace = -1,
                    .recency = 0,
                    .enabled = command.enabled};
        entry.bits = entry.name.bits | entry.words.bits | entry.group.bits;
        entries_.push_back(std::move(entry));
    }
    setRecent(recent);
}

qsizetype CommandIndex::size() const noexcept {
    return static_cast<qsizetype>(entries_.size());
}

void CommandIndex::setRecent(const QStringList& recent) {
    for (Entry& entry : entries_) {
        const qsizetype place = recent.indexOf(entry.id);
        entry.recentPlace = place < kRecentCommands ? place : -1;
        entry.recency = entry.recentPlace < 0
                            ? 0
                            : static_cast<int>(kRecentCommands - entry.recentPlace) * kRecency;
    }
}

QList<PaletteMatch> CommandIndex::find(QStringView text, const QList<PaletteMatch>* among) const {
    const QString query = foldForSearch(text);
    const Tokens tokens = tokensOf(query);
    const auto count = static_cast<qsizetype>(entries_.size());
    QList<PaletteMatch> matches;
    if (tokens.empty()) {
        // Every command: the recent ones, the latest first, then the others
        // that can run in their order, then those that cannot.
        matches.reserve(count);
        std::vector<qsizetype> recent;
        for (qsizetype i = 0; i < count; ++i) {
            const Entry& entry = entries_[static_cast<std::size_t>(i)];
            if (entry.recentPlace >= 0 && entry.enabled) {
                recent.push_back(i);
            }
        }
        std::ranges::stable_sort(recent, {}, [this](qsizetype i) {
            return entries_[static_cast<std::size_t>(i)].recentPlace;
        });
        for (const qsizetype i : recent) {
            matches.append({.command = i, .score = 0, .marks = {}, .recent = true});
        }
        for (const bool enabled : {true, false}) {
            for (qsizetype i = 0; i < count; ++i) {
                const Entry& entry = entries_[static_cast<std::size_t>(i)];
                const bool listed = entry.recentPlace >= 0 && entry.enabled;
                if (entry.enabled == enabled && !listed) {
                    matches.append({.command = i, .score = 0, .marks = {}, .recent = false});
                }
            }
        }
        return matches;
    }

    const std::span<const Token> words(tokens);
    const auto consider = [&](qsizetype i) {
        NameMarks marks;
        const int score = scoreOf(words, entries_[static_cast<std::size_t>(i)], marks);
        if (score != kNotFound) {
            matches.append({.command = i, .score = score, .marks = {}, .recent = false});
        }
    };
    if (among != nullptr) {
        matches.reserve(among->size());
        for (const PaletteMatch& match : *among) {
            if (match.command >= 0 && match.command < count) {
                consider(match.command);
            }
        }
    } else {
        for (qsizetype i = 0; i < count; ++i) {
            consider(i);
        }
    }
    // Ties keep the commands' order, whichever list they were searched in.
    std::ranges::sort(matches, [this](const PaletteMatch& a, const PaletteMatch& b) {
        const bool aRuns = entries_[static_cast<std::size_t>(a.command)].enabled;
        const bool bRuns = entries_[static_cast<std::size_t>(b.command)].enabled;
        if (aRuns != bRuns) {
            return aRuns;
        }
        if (a.score != b.score) {
            return a.score > b.score;
        }
        return a.command < b.command;
    });
    return matches;
}

QList<qsizetype> CommandIndex::marks(QStringView text, qsizetype command) const {
    if (command < 0 || command >= size()) {
        return {};
    }
    const QString query = foldForSearch(text);
    const Tokens tokens = tokensOf(query);
    if (tokens.empty()) {
        return {};
    }
    NameMarks marks;
    const std::span<const Token> words(tokens);
    if (scoreOf(words, entries_[static_cast<std::size_t>(command)], marks) == kNotFound) {
        return {};
    }
    return marks.positions();
}

QList<PaletteMatch> searchCommands(const QString& text, std::span<const PaletteCommand> commands,
                                   const QStringList& recent) {
    const CommandIndex index(commands, recent);
    QList<PaletteMatch> matches = index.find(text);
    for (PaletteMatch& match : matches) {
        match.marks = index.marks(text, match.command);
    }
    return matches;
}

QString markedName(const QString& name, const QList<qsizetype>& marks) {
    QString marked;
    qsizetype at = 0;
    qsizetype mark = 0;
    while (at < name.size()) {
        const bool bold = mark < marks.size() && marks[mark] == at;
        qsizetype end = at;
        while (end < name.size() && (mark < marks.size() && marks[mark] == end) == bold) {
            mark += bold ? 1 : 0;
            ++end;
        }
        const QString part = name.sliced(at, end - at).toHtmlEscaped();
        marked += bold ? QStringLiteral("<b>%1</b>").arg(part) : part;
        at = end;
    }
    return marked;
}

CommandSearch::CommandSearch(QObject* parent) : QAbstractListModel(parent) {}

CommandSearch::~CommandSearch() = default;

void CommandSearch::setSettingsFile(const QString& file) {
    settingsFile_ = file;
}

void CommandSearch::setRemember(bool remember) {
    if (remember == remember_) {
        return;
    }
    remember_ = remember;
    if (remember_) {
        const auto settings =
            settingsFile_.isEmpty()
                ? std::make_unique<QSettings>()
                : std::make_unique<QSettings>(settingsFile_, QSettings::IniFormat);
        recent_ = settings->value(kKey).toStringList().mid(0, kRecentLimit);
        index_.setRecent(recent_);
        forgetSteps();
        emit recentChanged();
    }
    emit rememberChanged();
}

void CommandSearch::setRecentHeading(const QString& heading) {
    if (heading == recentHeading_) {
        return;
    }
    recentHeading_ = heading;
    if (!rows_.empty()) {
        emit dataChanged(index(0), index(count() - 1), {HeadingRole});
    }
    emit headingsChanged();
}

void CommandSearch::setOtherHeading(const QString& heading) {
    if (heading == otherHeading_) {
        return;
    }
    otherHeading_ = heading;
    if (!rows_.empty()) {
        emit dataChanged(index(0), index(count() - 1), {HeadingRole});
    }
    emit headingsChanged();
}

int CommandSearch::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : count();
}

QVariant CommandSearch::data(const QModelIndex& index, int role) const {
    if (!checkIndex(index, CheckIndexOption::IndexIsValid | CheckIndexOption::ParentIsInvalid)) {
        return {};
    }
    const auto at = static_cast<std::size_t>(index.row());
    const Row& row = rows_[at];
    const PaletteCommand* command = nullptr;
    const Shown* shown = nullptr;
    if (row.command == Lead) {
        command = &lead_;
        shown = &leadShown_;
    } else if (row.command >= 0 && static_cast<std::size_t>(row.command) < commands_.size()) {
        command = &commands_[static_cast<std::size_t>(row.command)];
        shown = &shown_[static_cast<std::size_t>(row.command)];
    }
    // Every role has a value of its type on every row, so that a delegate's
    // required properties always take what they are given.
    switch (role) {
    case HeadingRole:
        return row.heading ? (row.recent ? recentHeading_ : otherHeading_) : QString();
    case MarkedRole:
        if (command == nullptr) {
            return QString();
        }
        if (!markedMade_[at]) {
            marked_[at] =
                markedName(command->name, row.command == Lead ? QList<qsizetype>{}
                                                              : index_.marks(text_, row.command));
            markedMade_[at] = true;
        }
        return marked_[at];
    case GroupRole:
        return command != nullptr ? command->group : QString();
    case KeysRole:
        return shown != nullptr ? shown->keys : QString();
    case RunsRole:
        return command != nullptr && command->enabled;
    case ChosenRole:
        return shown != nullptr && shown->chosen;
    case NameRole:
        return command != nullptr ? command->name : QString();
    default:
        return {};
    }
}

QHash<int, QByteArray> CommandSearch::roleNames() const {
    static const QHash<int, QByteArray> names{
        {HeadingRole, "heading"}, {MarkedRole, "marked"}, {GroupRole, "group"}, {KeysRole, "keys"},
        {RunsRole, "runs"},       {ChosenRole, "chosen"}, {NameRole, "name"},
    };
    return names;
}

void CommandSearch::setCommands(const QVariantList& commands) {
    std::vector<PaletteCommand> list;
    std::vector<Shown> shown;
    list.reserve(static_cast<std::size_t>(commands.size()));
    shown.reserve(static_cast<std::size_t>(commands.size()));
    for (const QVariant& entry : commands) {
        const QVariantMap map = entry.toMap();
        list.push_back({
            .id = map.value(QStringLiteral("id")).toString(),
            .name = map.value(QStringLiteral("name")).toString(),
            .group = map.value(QStringLiteral("group")).toString(),
            .words = map.value(QStringLiteral("words")).toString(),
            .enabled = map.value(QStringLiteral("enabled"), true).toBool(),
        });
        shown.push_back({
            .keys = map.value(QStringLiteral("keys")).toString(),
            .chosen = map.value(QStringLiteral("chosen")).toBool(),
        });
    }
    commands_ = std::move(list);
    shown_ = std::move(shown);
    index_ = CommandIndex(commands_, recent_);
    forgetSteps();
    // The rows still point at the places of the commands before: what they
    // show changes until the next find.
    if (!rows_.empty()) {
        marked_.assign(rows_.size(), QString());
        markedMade_.assign(rows_.size(), false);
        emit dataChanged(index(0), index(count() - 1));
    }
}

void CommandSearch::find(const QString& text, const QVariant& lead) {
    const QVariantMap given = lead.toMap();
    bool hasLead = !given.isEmpty();
    if (hasLead) {
        lead_ = {
            .id = given.value(QStringLiteral("id")).toString(),
            .name = given.value(QStringLiteral("name")).toString(),
            .group = given.value(QStringLiteral("group")).toString(),
            .words = {},
            .enabled = given.value(QStringLiteral("enabled"), true).toBool(),
        };
        leadShown_ = {
            .keys = given.value(QStringLiteral("keys")).toString(),
            .chosen = given.value(QStringLiteral("chosen")).toBool(),
        };
    }

    const QString folded = foldForSearch(text);
    const bool blank = std::ranges::all_of(folded, [](QChar c) { return c == u' '; });
    QList<PaletteMatch> matches;
    if (blank) {
        forgetSteps();
        matches = index_.find(text);
    } else {
        // Back to the longest text searched that this one extends: what it
        // found is all this one can find.
        while (!steps_.empty() && !folded.startsWith(steps_.back().folded)) {
            steps_.pop_back();
        }
        if (!steps_.empty() && steps_.back().folded == folded) {
            matches = steps_.back().matches;
        } else {
            matches = index_.find(text, steps_.empty() ? nullptr : &steps_.back().matches);
            if (steps_.size() == kSteps) {
                steps_.erase(steps_.begin());
            }
            steps_.push_back({.folded = folded, .matches = matches});
        }
    }
    text_ = text;
    if (!matches.empty() && given.value(QStringLiteral("onlyIfEmpty")).toBool()) {
        hasLead = false;
    }

    std::vector<Row> rows;
    rows.reserve(static_cast<std::size_t>(matches.size()) + 3);
    if (hasLead) {
        rows.push_back({.command = Lead, .heading = false, .recent = false});
    }
    std::optional<bool> headed;
    for (const PaletteMatch& match : matches) {
        if (blank && headed != match.recent) {
            rows.push_back({.command = NoCommand, .heading = true, .recent = match.recent});
            headed = match.recent;
        }
        rows.push_back(
            {.command = static_cast<int>(match.command), .heading = false, .recent = match.recent});
    }
    found_ = static_cast<int>(matches.size()) + (hasLead ? 1 : 0);
    setRows(std::move(rows));
}

void CommandSearch::setRows(std::vector<Row> rows) {
    const int before = count();
    const auto after = static_cast<int>(rows.size());
    const auto take = [this, &rows] {
        rows_ = std::move(rows);
        marked_.assign(rows_.size(), QString());
        markedMade_.assign(rows_.size(), false);
    };
    // The rows both lists have change in place: a view keeps their items.
    if (after > before) {
        beginInsertRows({}, before, after - 1);
        take();
        endInsertRows();
    } else if (after < before) {
        beginRemoveRows({}, after, before - 1);
        take();
        endRemoveRows();
    } else {
        take();
    }
    if (const int kept = std::min(before, after); kept > 0) {
        emit dataChanged(index(0), index(kept - 1));
    }
    ++revision_;
    if (after != before) {
        emit countChanged();
    }
    emit revisionChanged();
}

void CommandSearch::forgetSteps() {
    steps_.clear();
}

int CommandSearch::commandAt(int row) const {
    if (row < 0 || row >= count()) {
        return NoCommand;
    }
    const Row& shown = rows_[static_cast<std::size_t>(row)];
    if (shown.heading) {
        return NoCommand;
    }
    if (shown.command == Lead ||
        (shown.command >= 0 && static_cast<std::size_t>(shown.command) < commands_.size())) {
        return shown.command;
    }
    return NoCommand;
}

QVariantMap CommandSearch::typed(const QString& text) const {
    // Each of them has a figure: most of what is typed has none.
    if (std::ranges::none_of(text, [](QChar c) { return c.isDigit(); })) {
        return {};
    }
    using Option = QRegularExpression::PatternOption;
    static const QRegularExpression measure(QStringLiteral(R"(^\s*[mbc]?\s*(\d{1,4})\s*$)"),
                                            Option::CaseInsensitiveOption);
    static const QRegularExpression tempoBefore(
        QStringLiteral(R"(^\s*(?:tempo|bpm|q\s*=)\s*(\d{1,3})\s*$)"),
        Option::CaseInsensitiveOption);
    static const QRegularExpression tempoAfter(QStringLiteral(R"(^\s*(\d{1,3})\s*bpm\s*$)"),
                                               Option::CaseInsensitiveOption);
    static const QRegularExpression meter(QStringLiteral(R"(^\s*(\d{1,2})\s*/\s*(\d{1,3})\s*$)"));

    if (const auto match = measure.match(text); match.hasMatch()) {
        return {{QStringLiteral("kind"), QStringLiteral("measure")},
                {QStringLiteral("number"), match.captured(1).toInt()}};
    }
    auto tempo = tempoBefore.match(text);
    if (!tempo.hasMatch()) {
        tempo = tempoAfter.match(text);
    }
    if (tempo.hasMatch()) {
        const int bpm = tempo.captured(1).toInt();
        bool valid = true;
        try {
            const core::Tempo checked(bpm);
            static_cast<void>(checked);
        } catch (const std::invalid_argument&) {
            valid = false;
        }
        return {{QStringLiteral("kind"), QStringLiteral("tempo")},
                {QStringLiteral("bpm"), bpm},
                {QStringLiteral("valid"), valid},
                {QStringLiteral("minBpm"), static_cast<int>(core::Tempo::kMinBpm)},
                {QStringLiteral("maxBpm"), static_cast<int>(core::Tempo::kMaxBpm)}};
    }
    if (const auto time = meter.match(text); time.hasMatch()) {
        const int numerator = time.captured(1).toInt();
        const int denominator = time.captured(2).toInt();
        bool valid = true;
        try {
            const core::TimeSignature checked(numerator, denominator);
            static_cast<void>(checked);
        } catch (const std::invalid_argument&) {
            valid = false;
        }
        return {{QStringLiteral("kind"), QStringLiteral("timeSignature")},
                {QStringLiteral("numerator"), numerator},
                {QStringLiteral("denominator"), denominator},
                {QStringLiteral("valid"), valid}};
    }
    return {};
}

void CommandSearch::used(const QString& id) {
    if (id.isEmpty()) {
        return;
    }
    recent_.removeAll(id);
    recent_.prepend(id);
    recent_ = recent_.mid(0, kRecentLimit);
    index_.setRecent(recent_);
    forgetSteps();
    if (remember_) {
        const auto settings =
            settingsFile_.isEmpty()
                ? std::make_unique<QSettings>()
                : std::make_unique<QSettings>(settingsFile_, QSettings::IniFormat);
        settings->setValue(kKey, recent_);
    }
    emit recentChanged();
}

} // namespace ghostnote::app
