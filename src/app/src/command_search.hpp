// SPDX-License-Identifier: AGPL-3.0-or-later
// Finding a command of the window by what is typed: the command palette's
// ranking and the rows it shows (ADR-0135, ADR-0420), apart from QML so that
// it is tested.
#pragma once

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>

#include <span>
#include <vector>

namespace ghostnote::app {

/// How many commands used last the palette keeps, the latest first.
inline constexpr qsizetype kRecentCommands = 8;

/// A command as the palette searches it.
struct PaletteCommand {
    /// What names it from one start to the next, whatever the language.
    QString id{};
    /// What it is called, as the window shows it.
    QString name{};
    /// Where it belongs: a menu, a group of the note effects.
    QString group{};
    /// More words that find it: the signs the score writes for it (P.M., 8va),
    /// other names it goes by.
    QString words{};
    /// Whether it can run now.
    bool enabled = true;
};

/// A command found.
struct PaletteMatch {
    /// Its index in the commands searched.
    qsizetype command = -1;
    /// How well it matched: higher is better.
    int score = 0;
    /// The positions in its name of the letters that what was typed matched,
    /// in order. `CommandIndex::find` leaves them out: `CommandIndex::marks`
    /// gives them for the rows that show.
    QList<qsizetype> marks{};
    /// Listed first for having been used last, with nothing typed.
    bool recent = false;
};

/// `text` as the search compares it: no capitals or accents, each character
/// for one of the text's, so that a position in one is the same in the
/// other; what is neither a letter nor a digit becomes a space.
[[nodiscard]] QString foldForSearch(QStringView text);

/// The commands made ready to search, once for every text typed: each name,
/// group and set of words folded, split into words and sketched as the
/// characters it holds, so that a word typed is compared only with the
/// fields that hold all its characters.
class CommandIndex {
public:
    CommandIndex();
    /// `recent` are the ids of the commands used last, the latest first.
    CommandIndex(std::span<const PaletteCommand> commands, const QStringList& recent);
    CommandIndex(const CommandIndex&) = delete;
    CommandIndex& operator=(const CommandIndex&) = delete;
    CommandIndex(CommandIndex&& other) noexcept;
    CommandIndex& operator=(CommandIndex&& other) noexcept;
    ~CommandIndex();

    [[nodiscard]] qsizetype size() const noexcept;

    /// Takes a new list of the commands used last.
    void setRecent(const QStringList& recent);

    /// What `text` finds, best first, as `searchCommands` lists it but with
    /// no marks. With `among`, only those commands are searched: what a
    /// shorter text found, for every word typed must be found and a word
    /// that grows finds nothing its start did not (ADR-0420).
    [[nodiscard]] QList<PaletteMatch> find(QStringView text,
                                           const QList<PaletteMatch>* among = nullptr) const;
    /// The positions in the name of `command` of the letters that `text`
    /// matched, in order; none when it does not match.
    [[nodiscard]] QList<qsizetype> marks(QStringView text, qsizetype command) const;

    /// A command made ready, as the source that searches it defines it.
    struct Entry;

private:
    std::vector<Entry> entries_;
};

/// The commands that `text` finds, best first. Each word typed must be found
/// in a command's name, its words or its group: as a whole word, the start of
/// one, the initials of its words ("pm", Palm mute), inside a word, or as
/// letters in order of which the first starts a word. Capitals and accents do
/// not count. The name counts most; a name that what was typed covers more of
/// comes first. Commands that cannot run come after those that can; among
/// close matches, those in `recent` (ids, the latest first) come first.
/// With nothing typed, every command: the recent ones, then the others in
/// their order, then those that cannot run.
[[nodiscard]] QList<PaletteMatch> searchCommands(const QString& text,
                                                 std::span<const PaletteCommand> commands,
                                                 const QStringList& recent);

/// `name` as rich text, the letters at `marks` in bold, the rest escaped.
[[nodiscard]] QString markedName(const QString& name, const QList<qsizetype>& marks);

/// The command palette's search and the rows it shows: the commands the
/// window offers now, what a text finds among them, and the commands used
/// last. Those are kept in the settings for the next start only while
/// `remember` is on (off for checks and screenshots); the list is read when
/// it turns on.
///
/// As a list model, each row is a heading (`heading`, with nothing typed) or
/// a command: `marked` (its name as rich text, what matched in bold, made only
/// for the rows a view asks for), `group`, `keys`, `runs` and `chosen`;
/// `commandAt` says which command a row is. A new text changes the rows in
/// place, so that a view keeps the items it made.
class CommandSearch : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(bool remember READ remember WRITE setRemember NOTIFY rememberChanged)
    /// The ids of the commands used last, the latest first.
    Q_PROPERTY(QStringList recent READ recent NOTIFY recentChanged)
    /// How many rows show: headings and commands.
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    /// How many commands the text found, the lead included.
    Q_PROPERTY(int found READ found NOTIFY revisionChanged)
    /// Grows each time the rows change, for bindings that read them.
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)
    /// The headings shown with nothing typed, in the palette's language.
    Q_PROPERTY(
        QString recentHeading READ recentHeading WRITE setRecentHeading NOTIFY headingsChanged)
    Q_PROPERTY(QString otherHeading READ otherHeading WRITE setOtherHeading NOTIFY headingsChanged)

public:
    static constexpr qsizetype kRecentLimit = kRecentCommands;
    /// What `commandAt` says of the lead, and of a heading or no row.
    enum Special : int { Lead = -1, NoCommand = -2 };
    Q_ENUM(Special)

    enum Role : int {
        HeadingRole = Qt::UserRole + 1,
        MarkedRole,
        GroupRole,
        KeysRole,
        RunsRole,
        ChosenRole,
        NameRole, ///< the name as it is written, without the marks
    };
    Q_ENUM(Role)

    explicit CommandSearch(QObject* parent = nullptr);
    ~CommandSearch() override;

    [[nodiscard]] bool remember() const noexcept { return remember_; }
    void setRemember(bool remember);

    /// Keeps the list in this INI file instead of the app's settings (tests).
    void setSettingsFile(const QString& file);

    [[nodiscard]] QStringList recent() const { return recent_; }
    [[nodiscard]] int count() const noexcept { return static_cast<int>(rows_.size()); }
    [[nodiscard]] int found() const noexcept { return found_; }
    [[nodiscard]] int revision() const noexcept { return revision_; }
    [[nodiscard]] QString recentHeading() const { return recentHeading_; }
    void setRecentHeading(const QString& heading);
    [[nodiscard]] QString otherHeading() const { return otherHeading_; }
    void setOtherHeading(const QString& heading);

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    /// The commands to search: maps of `id`, `name`, `group`, `words`,
    /// `keys` (as shown), `enabled` (true when left out) and `chosen`. The
    /// rows show them at their old places until the next `find`.
    Q_INVOKABLE void setCommands(const QVariantList& commands);
    /// Shows what `text` finds, best first; first `lead` when it is a map of
    /// `name`, `group`, `keys`, `enabled` and `chosen`: a command that what
    /// was typed names beyond the names (a measure, a tempo). A text that
    /// grows searches only what the shorter one found, and one cut back to a
    /// text searched before shows its rows again without searching. Set onlyIfEmpty
    /// on a lead to offer it only when no command matches (ADR-0452).
    Q_INVOKABLE void find(const QString& text, const QVariant& lead = {});
    /// The command at `row`: its index in the commands set, `Lead`, or
    /// `NoCommand` for a heading or no row.
    Q_INVOKABLE [[nodiscard]] int commandAt(int row) const;
    /// What `text` says beyond the commands' names, read with core's limits:
    /// a map of `kind` ("measure", "tempo" or "timeSignature") and, for a
    /// measure, `number` (as typed, from 1); for a tempo, `bpm`, `valid`,
    /// `minBpm` and `maxBpm`; for a time signature, `numerator`,
    /// `denominator` and `valid`. Empty when `text` is none of them.
    Q_INVOKABLE [[nodiscard]] QVariantMap typed(const QString& text) const;
    /// Puts a command at the top of the recent ones.
    Q_INVOKABLE void used(const QString& id);

signals:
    void rememberChanged();
    void recentChanged();
    void countChanged();
    void revisionChanged();
    void headingsChanged();

private:
    // What a command shows besides its name.
    struct Shown {
        QString keys;
        bool chosen = false;
    };
    // A row: a heading, the lead, or a command found.
    struct Row {
        int command = NoCommand;
        bool heading = false;
        bool recent = false;
    };
    // A text searched and what it found, kept while it can grow.
    struct Step {
        QString folded;
        QList<PaletteMatch> matches;
    };

    void setRows(std::vector<Row> rows);
    void forgetSteps();

    std::vector<PaletteCommand> commands_;
    std::vector<Shown> shown_;
    CommandIndex index_;
    std::vector<Step> steps_;
    std::vector<Row> rows_;
    // The rows' names as rich text, made when a view first asks.
    mutable std::vector<QString> marked_;
    mutable std::vector<bool> markedMade_;
    QString text_;
    PaletteCommand lead_;
    Shown leadShown_;
    QStringList recent_;
    QString recentHeading_;
    QString otherHeading_;
    QString settingsFile_;
    int found_ = 0;
    int revision_ = 0;
    bool remember_ = false;
};

} // namespace ghostnote::app
