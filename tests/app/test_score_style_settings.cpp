// SPDX-License-Identifier: AGPL-3.0-or-later
#include "window_state.hpp"
#include <QTemporaryDir>
#include <catch2/catch_test_macros.hpp>

using ghostnote::app::WindowState;

TEST_CASE("Score style: window preferences survive restart without touching the song",
          "[app][style]") {
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("style.ini"));
    WindowState window;
    window.setSettingsFile(file);
    window.setRemember(true);
    REQUIRE(window.property("scoreStyle").toString() == QStringLiteral("Bravura"));
    REQUIRE(window.property("staffStroke").toString() == QStringLiteral("auto"));
    REQUIRE(window.setProperty("scoreStyle", QStringLiteral("Petaluma")));
    REQUIRE(window.setProperty("staffStroke", QStringLiteral("fine")));
    window.save();
    WindowState restored;
    restored.setSettingsFile(file);
    restored.setRemember(true);
    CHECK(restored.property("scoreStyle").toString() == QStringLiteral("Petaluma"));
    CHECK(restored.property("staffStroke").toString() == QStringLiteral("fine"));
}
