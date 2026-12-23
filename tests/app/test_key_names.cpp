// SPDX-License-Identifier: AGPL-3.0-or-later
// The keys the menus and the buttons name, in the platform's own words.
#include "key_names.hpp"
#include <QString>
#include <QtGlobal>
#include <catch2/catch_test_macros.hpp>

TEST_CASE("key names: in the platform's own words") {
    const ghostnote::app::KeyNames names;
#ifdef Q_OS_MACOS
    // The Command sign stands for Ctrl, and no word is spelt out.
    CHECK(names.native(QStringLiteral("Ctrl+O")) == QStringLiteral("⌘O"));
    CHECK_FALSE(names.native(QStringLiteral("Ctrl+Shift+Down")).contains(QStringLiteral("Ctrl")));
#else
    CHECK(names.native(QStringLiteral("Ctrl+O")) == QStringLiteral("Ctrl+O"));
    CHECK(names.native(QStringLiteral("Ctrl+Shift+Down")) == QStringLiteral("Ctrl+Shift+Down"));
    CHECK(names.native(QStringLiteral("Ctrl+Ins")) == QStringLiteral("Ctrl+Ins"));
    CHECK(names.native(QStringLiteral("Ctrl+Return")) == QStringLiteral("Ctrl+Enter"));
#endif
    CHECK(names.native(QStringLiteral("F2")) == QStringLiteral("F2"));
    CHECK(names.native(QString()).isEmpty());
}
