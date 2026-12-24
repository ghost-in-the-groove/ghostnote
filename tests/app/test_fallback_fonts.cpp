// SPDX-License-Identifier: AGPL-3.0-or-later
// The fonts for characters the interface's own font lacks, loaded on a worker
// while the interface thread writes with them (ADR-0494). Only that both can at
// once: which fonts there are to load is the system's.
#include "fallback_fonts.hpp"
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QString>
#include <catch2/catch_test_macros.hpp>

TEST_CASE("Fallback fonts: a worker loads them while the interface writes", "[app][fonts]") {
    const QString text = QStringLiteral("\u266d\u25be");
    auto loading = ghostnote::app::loadFallbackFonts(QGuiApplication::font());
    // At the same time, as a panel that opens during the load would.
    const double during = QFontMetricsF(QGuiApplication::font()).horizontalAdvance(text);
    loading.waitForFinished();
    CHECK(loading.isFinished());
    CHECK(during == QFontMetricsF(QGuiApplication::font()).horizontalAdvance(text));
}
