// SPDX-License-Identifier: AGPL-3.0-or-later
// The preferences table (ADR-0462) declares each preference once; WindowState
// reads, writes, validates and clamps from it. This walks the whole table so
// that a new row is held to the same rules, and so that a default stated in
// one place cannot drift from the value the window starts with.
#include <QByteArray>
#include <QJSEngine>
#include <QJSValue>
#include <QMetaObject>
#include <QMetaProperty>
#include <QQmlEngine>
#include <QSet>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <preferences.hpp>
#include <window_state.hpp>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace {

using ghostnote::app::WindowState;
using ghostnote::app::preferences::Kind;
using ghostnote::app::preferences::Preference;
namespace prefs = ghostnote::app::preferences;

QByteArray keyOf(const Preference& preference) {
    return QByteArray(preference.key.data(), static_cast<qsizetype>(preference.key.size()));
}

QString settingsKey(const Preference& preference) {
    return QStringLiteral("window/") + QString::fromLatin1(keyOf(preference));
}

QString text(std::string_view name) {
    return QString::fromLatin1(name.data(), static_cast<qsizetype>(name.size()));
}

// A value this preference accepts that is not its default.
QVariant otherValue(const Preference& preference) {
    switch (preference.kind) {
    case Kind::Flag:
        return !preference.defaultFlag();
    case Kind::Range:
        return preference.defaultNumber == preference.high ? preference.low : preference.high;
    case Kind::Numbers:
        for (const int number : preference.numbers) {
            if (number != preference.defaultNumber) {
                return number;
            }
        }
        break;
    case Kind::Names:
        for (const std::string_view name : preference.names) {
            if (name != preference.defaultText) {
                return text(name);
            }
        }
        break;
    case Kind::Text:
        return QStringLiteral("sample");
    }
    return {};
}

// A value this preference refuses, or an invalid variant when it takes any.
QVariant refusedValue(const Preference& preference) {
    switch (preference.kind) {
    case Kind::Numbers: {
        const int top = *std::ranges::max_element(preference.numbers);
        return top + 1;
    }
    case Kind::Names:
        return QStringLiteral("no such choice");
    default:
        return {};
    }
}

// The properties WindowState has that are not preferences: what the window
// owns and puts back, not what a person sets.
const QStringList kNotPreferences{
    QStringLiteral("remember"),    QStringLiteral("settingsFile"), QStringLiteral("restored"),
    QStringLiteral("appWindow"),   QStringLiteral("geometry"),     QStringLiteral("maximized"),
    QStringLiteral("panels"),      QStringLiteral("lowerLanes"),   QStringLiteral("lowerEffect"),
    QStringLiteral("lowerRig"),    QStringLiteral("zoom"),         QStringLiteral("lastSong"),
    QStringLiteral("lastMeasure"), QStringLiteral("writing")};

} // namespace

TEST_CASE("Preferences table: each row is well formed", "[app][preferences]") {
    QSet<QByteArray> keys;
    for (const Preference& preference : prefs::kAll) {
        INFO(preference.key);
        CHECK(!preference.key.empty());
        CHECK(!keys.contains(keyOf(preference)));
        keys.insert(keyOf(preference));
        CHECK(std::ranges::find(prefs::kSections, preference.section) != prefs::kSections.end());
        CHECK(prefs::find(preference.key) == &preference);

        switch (preference.kind) {
        case Kind::Flag:
            CHECK((preference.defaultNumber == 0 || preference.defaultNumber == 1));
            break;
        case Kind::Range:
            CHECK(preference.low < preference.high);
            CHECK(preference.acceptNumber(preference.defaultNumber) == preference.defaultNumber);
            break;
        case Kind::Numbers:
            CHECK(!preference.numbers.empty());
            CHECK(preference.acceptNumber(preference.defaultNumber) == preference.defaultNumber);
            break;
        case Kind::Names:
            CHECK(!preference.names.empty());
            CHECK(preference.acceptName(preference.defaultText) == preference.defaultText);
            break;
        case Kind::Text:
            CHECK(preference.acceptName(preference.defaultText) == preference.defaultText);
            break;
        }
        // No choice is listed twice.
        auto numbers = std::vector<int>(preference.numbers.begin(), preference.numbers.end());
        std::ranges::sort(numbers);
        CHECK(std::ranges::adjacent_find(numbers) == numbers.end());
        auto names = std::vector<std::string>(preference.names.begin(), preference.names.end());
        std::ranges::sort(names);
        CHECK(std::ranges::adjacent_find(names) == names.end());
    }
    CHECK(prefs::find("no such preference") == nullptr);
}

TEST_CASE("Preferences table: every row is a property of WindowState and every property is a row",
          "[app][preferences]") {
    const QMetaObject& meta = WindowState::staticMetaObject;
    QStringList rows;
    for (const Preference& preference : prefs::kAll) {
        INFO(preference.key);
        rows.append(QString::fromLatin1(keyOf(preference)));
        const int index = meta.indexOfProperty(keyOf(preference).constData());
        REQUIRE(index >= 0);
        const QMetaProperty property = meta.property(index);
        CHECK(property.isWritable());
        switch (preference.kind) {
        case Kind::Flag:
            CHECK(property.metaType().id() == QMetaType::Bool);
            break;
        case Kind::Range:
        case Kind::Numbers:
            CHECK(property.metaType().id() == QMetaType::Int);
            break;
        case Kind::Names:
        case Kind::Text:
            CHECK(property.metaType().id() == QMetaType::QString);
            break;
        }
    }
    // A property that is neither a row nor one of the window's own would be
    // kept by nobody: a preference added without its row.
    for (int index = meta.propertyOffset(); index < meta.propertyCount(); ++index) {
        const QString name = QString::fromLatin1(meta.property(index).name());
        INFO(name.toStdString());
        CHECK((rows.contains(name) || kNotPreferences.contains(name)));
    }
}

TEST_CASE("Preferences table: the window starts with each default", "[app][preferences]") {
    const WindowState state;
    for (const Preference& preference : prefs::kAll) {
        INFO(preference.key);
        CHECK(state.property(keyOf(preference).constData()) == prefs::defaultValue(preference));
    }
}

TEST_CASE("Preferences table: every preference round-trips through the settings",
          "[app][preferences]") {
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("settings.ini"));
    {
        WindowState state;
        state.setSettingsFile(file);
        state.setRemember(true);
        for (const Preference& preference : prefs::kAll) {
            INFO(preference.key);
            const QVariant other = otherValue(preference);
            REQUIRE(other.isValid());
            REQUIRE(state.setProperty(keyOf(preference).constData(), other));
            CHECK(state.property(keyOf(preference).constData()) == other);
        }
        state.save();
    }
    const QSettings kept(file, QSettings::IniFormat);
    WindowState next;
    next.setSettingsFile(file);
    next.setRemember(true);
    for (const Preference& preference : prefs::kAll) {
        INFO(preference.key);
        const QVariant other = otherValue(preference);
        CHECK(kept.contains(settingsKey(preference)));
        CHECK(next.property(keyOf(preference).constData()) == other);
    }
}

TEST_CASE("Preferences table: a default is kept as a default", "[app][preferences]") {
    const QTemporaryDir dir;
    const QString file = dir.filePath(QStringLiteral("settings.ini"));
    {
        WindowState state;
        state.setSettingsFile(file);
        state.setRemember(true);
        state.save();
    }
    WindowState next;
    next.setSettingsFile(file);
    next.setRemember(true);
    for (const Preference& preference : prefs::kAll) {
        INFO(preference.key);
        CHECK(next.property(keyOf(preference).constData()) == prefs::defaultValue(preference));
    }
}

TEST_CASE("Preferences table: a value out of range is clamped, one that is not offered is refused",
          "[app][preferences]") {
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("settings.ini"));
    {
        QSettings stored(file, QSettings::IniFormat);
        for (const Preference& preference : prefs::kAll) {
            if (preference.kind == Kind::Range) {
                stored.setValue(settingsKey(preference), preference.low - 1000);
            } else if (const QVariant refused = refusedValue(preference); refused.isValid()) {
                stored.setValue(settingsKey(preference), refused);
            }
        }
    }
    WindowState read;
    read.setSettingsFile(file);
    read.setRemember(true);
    for (const Preference& preference : prefs::kAll) {
        INFO(preference.key);
        const QByteArray key = keyOf(preference);
        if (preference.kind == Kind::Range) {
            // Read back below the range, it is the least; set above it, the most.
            CHECK(read.property(key.constData()).toInt() == preference.low);
            read.setProperty(key.constData(), preference.high + 1000);
            CHECK(read.property(key.constData()).toInt() == preference.high);
            read.setProperty(key.constData(), preference.low - 1000);
            CHECK(read.property(key.constData()).toInt() == preference.low);
        } else if (const QVariant refused = refusedValue(preference); refused.isValid()) {
            // Read back, a value not offered is the default; set, it is not taken.
            CHECK(read.property(key.constData()) == prefs::defaultValue(preference));
            read.setProperty(key.constData(), otherValue(preference));
            read.setProperty(key.constData(), refused);
            CHECK(read.property(key.constData()) == otherValue(preference));
        }
    }
}

TEST_CASE("Preferences table: QML reads defaults, ranges and choices from WindowState",
          "[app][preferences]") {
    WindowState state;
    QJSEngine engine;
    QQmlEngine::setObjectOwnership(&state, QQmlEngine::CppOwnership);
    engine.globalObject().setProperty(QStringLiteral("state"), engine.newQObject(&state));

    const QJSValue digit = engine.evaluate(QStringLiteral("state.preference('secondDigit')"));
    REQUIRE(digit.isObject());
    CHECK(digit.property(QStringLiteral("default")).toInt() == 700);
    CHECK(digit.property(QStringLiteral("kind")).toString() == QStringLiteral("numbers"));
    CHECK(digit.property(QStringLiteral("section")).toString() == QStringLiteral("editor"));
    CHECK(digit.property(QStringLiteral("choices")).toVariant().toList().size() == 3);

    const QJSValue height = engine.evaluate(QStringLiteral("state.preference('lowerPanelHeight')"));
    CHECK(height.property(QStringLiteral("min")).toInt() == WindowState::kLowestPanel);
    CHECK(height.property(QStringLiteral("max")).toInt() == WindowState::kHighestPanel);

    CHECK(engine.evaluate(QStringLiteral("Object.keys(state.preference('nothing')).length"))
              .toInt() == 0);
    CHECK(engine.evaluate(QStringLiteral("state.preferences().length")).toInt() ==
          static_cast<int>(prefs::kAll.size()));
}
