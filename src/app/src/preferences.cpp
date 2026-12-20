// SPDX-License-Identifier: AGPL-3.0-or-later
#include "preferences.hpp"

#include <cstdio>
#include <cstdlib>

namespace ghostnote::app::preferences {

namespace {

QString latin1(std::string_view text) {
    return QString::fromLatin1(text.data(), static_cast<qsizetype>(text.size()));
}

const char* kindName(Kind kind) {
    switch (kind) {
    case Kind::Flag:
        return "flag";
    case Kind::Range:
        return "range";
    case Kind::Numbers:
        return "numbers";
    case Kind::Names:
        return "names";
    case Kind::Text:
        return "text";
    }
    return "";
}

} // namespace

void unknownPreference(std::string_view key) {
    std::fprintf(stderr, "no such preference: %.*s\n", static_cast<int>(key.size()), key.data());
    std::abort();
}

QVariant defaultValue(const Preference& preference) {
    switch (preference.kind) {
    case Kind::Flag:
        return preference.defaultFlag();
    case Kind::Range:
    case Kind::Numbers:
        return preference.defaultNumber;
    case Kind::Names:
    case Kind::Text:
        return latin1(preference.defaultText);
    }
    return {};
}

QVariant readBack(const Preference& preference, const QVariant& stored) {
    switch (preference.kind) {
    case Kind::Flag:
        return stored.toBool();
    case Kind::Range:
    case Kind::Numbers:
        return preference.acceptNumber(stored.toInt()).value_or(preference.defaultNumber);
    case Kind::Names: {
        const QByteArray name = stored.toString().toLatin1();
        const auto accepted = preference.acceptName(
            std::string_view(name.constData(), static_cast<std::size_t>(name.size())));
        return accepted ? QVariant(latin1(*accepted)) : defaultValue(preference);
    }
    case Kind::Text:
        return stored.toString();
    }
    return {};
}

QVariantMap describe(const Preference& preference) {
    QVariantMap map{{QStringLiteral("key"), latin1(preference.key)},
                    {QStringLiteral("section"), latin1(preference.section)},
                    {QStringLiteral("kind"), QString::fromLatin1(kindName(preference.kind))},
                    {QStringLiteral("default"), defaultValue(preference)}};
    if (preference.kind == Kind::Range) {
        map.insert(QStringLiteral("min"), preference.low);
        map.insert(QStringLiteral("max"), preference.high);
    }
    QVariantList choices;
    for (const int number : preference.numbers) {
        choices.append(number);
    }
    for (const std::string_view name : preference.names) {
        choices.append(latin1(name));
    }
    if (!choices.isEmpty()) {
        map.insert(QStringLiteral("choices"), choices);
    }
    return map;
}

QVariantList describeAll() {
    QVariantList all;
    all.reserve(static_cast<qsizetype>(kAll.size()));
    for (const Preference& preference : kAll) {
        all.append(describe(preference));
    }
    return all;
}

} // namespace ghostnote::app::preferences
