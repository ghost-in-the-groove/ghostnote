// SPDX-License-Identifier: AGPL-3.0-or-later
// The rows a search shows: the ones that stay keep their items.
#include "found_rows.hpp"
#include <QPersistentModelIndex>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

namespace {

using ghostnote::app::FoundRows;

/// A row for each letter, whose text has `mark` after it.
QVariantList rowsOf(const QString& letters, const QString& mark = {}) {
    QVariantList rows;
    for (const QChar letter : letters) {
        rows.append(QVariantMap{{QStringLiteral("id"), QString(letter)},
                                {QStringLiteral("group"), QStringLiteral("letters")},
                                {QStringLiteral("text"), letter + mark}});
    }
    return rows;
}

QString shown(const FoundRows& model) {
    QString text;
    for (int row = 0; row < model.rowCount(); ++row) {
        text += model.data(model.index(row), FoundRows::ModelDataRole)
                    .toMap()
                    .value(QStringLiteral("text"))
                    .toString();
    }
    return text;
}

/// What a view that only heard the model's signals would show.
class View {
public:
    explicit View(const FoundRows& model) {
        const auto text = [&model](int row) {
            return model.data(model.index(row), FoundRows::ModelDataRole)
                .toMap()
                .value(QStringLiteral("text"))
                .toString();
        };
        QObject::connect(&model, &FoundRows::rowsInserted, &model,
                         [this, text](const QModelIndex&, int first, int last) {
                             for (int row = first; row <= last; ++row) {
                                 rows_.insert(row, text(row));
                             }
                         });
        QObject::connect(&model, &FoundRows::rowsRemoved, &model,
                         [this](const QModelIndex&, int first, int last) {
                             rows_.remove(first, last - first + 1);
                         });
        QObject::connect(&model, &FoundRows::rowsMoved, &model,
                         [this](const QModelIndex&, int from, int, const QModelIndex&, int to) {
                             rows_.move(from, to); // one row, and always up
                         });
        QObject::connect(&model, &FoundRows::dataChanged, &model,
                         [this, text](const QModelIndex& first, const QModelIndex& last) {
                             for (int row = first.row(); row <= last.row(); ++row) {
                                 rows_[row] = text(row);
                             }
                         });
    }
    View(const View&) = delete;
    View& operator=(const View&) = delete;

    [[nodiscard]] QString shown() const { return rows_.join(QString()); }

private:
    QStringList rows_;
};

} // namespace

TEST_CASE("Found rows: a text that grows and shrinks keeps the rows that stay",
          "[app][found-rows]") {
    FoundRows model;
    const View view(model);
    model.setProperty("key", QStringLiteral("id"));
    int resets = 0;
    int changed = 0;
    int said = 0;
    QObject::connect(&model, &FoundRows::modelReset, &model, [&] { ++resets; });
    QObject::connect(&model, &FoundRows::dataChanged, &model, [&] { ++changed; });
    QObject::connect(&model, &FoundRows::rowsChanged, &model, [&] { ++said; });

    model.setRows(rowsOf(QStringLiteral("abcdefg")));
    CHECK(shown(model) == QStringLiteral("abcdefg"));
    CHECK(model.data(model.index(0), FoundRows::GroupRole) == QStringLiteral("letters"));
    const QPersistentModelIndex kept = model.index(3); // d

    model.setRows(rowsOf(QStringLiteral("bdg")));
    CHECK(shown(model) == QStringLiteral("bdg"));
    CHECK(view.shown() == QStringLiteral("bdg"));
    CHECK(kept.row() == 1);
    model.setRows(rowsOf(QStringLiteral("abcdefg")));
    CHECK(shown(model) == QStringLiteral("abcdefg"));
    CHECK(kept.row() == 3);
    CHECK(changed == 0);
    CHECK(said == 3);

    // The same rows say nothing.
    model.setRows(rowsOf(QStringLiteral("abcdefg")));
    CHECK(said == 3);

    // In another order, with another text and with new ones between.
    model.setRows(rowsOf(QStringLiteral("gxdya"), QStringLiteral("+")));
    CHECK(shown(model) == QStringLiteral("g+x+d+y+a+"));
    CHECK(view.shown() == QStringLiteral("g+x+d+y+a+"));
    CHECK(kept.row() == 2);
    CHECK(changed == 1);

    model.setRows({});
    CHECK(model.rowCount() == 0);
    CHECK_FALSE(kept.isValid());
    CHECK(resets == 0);
}

TEST_CASE("Found rows: without a key each place keeps its item", "[app][found-rows]") {
    FoundRows model;
    const View view(model);
    model.setRows(rowsOf(QStringLiteral("abcd")));
    const QPersistentModelIndex first = model.index(0);
    model.setRows(rowsOf(QStringLiteral("cd")));
    CHECK(shown(model) == QStringLiteral("cd"));
    CHECK(view.shown() == QStringLiteral("cd"));
    CHECK(first.row() == 0);
    model.setRows(rowsOf(QStringLiteral("abcd")));
    CHECK(shown(model) == QStringLiteral("abcd"));
    CHECK(first.row() == 0);
}

TEST_CASE("Found rows: rows with the same key are all shown", "[app][found-rows]") {
    FoundRows model;
    const View view(model);
    model.setProperty("key", QStringLiteral("id"));
    for (const char* letters : {"aab", "ba", "abab", "a", "bbaa", "aa"}) {
        model.setRows(rowsOf(QString::fromLatin1(letters)));
        CHECK(shown(model) == QLatin1String(letters));
        CHECK(view.shown() == QLatin1String(letters));
    }
}
