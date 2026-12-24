// SPDX-License-Identifier: AGPL-3.0-or-later
// Catch2 runner for the app tests: fonts and painting need a QGuiApplication,
// which runs without a screen on the offscreen platform.
#include <QByteArray>
#include <QGuiApplication>
#include <QtGlobal>
#include <catch2/catch_session.hpp>

#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
#endif

int main(int argc, char* argv[]) {
#if defined(_MSC_VER) && defined(_DEBUG)
    // JUCE has the runtime list every block still held at the end: what Qt keeps
    // for the whole run takes up to half a minute to write, and fails no test.
    _CrtSetDbgFlag(_CrtSetDbgFlag(_CRTDBG_REPORT_FLAG) & ~_CRTDBG_LEAK_CHECK_DF);
#endif
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", QByteArrayLiteral("offscreen"));
    }
    QGuiApplication app(argc, argv);
    return Catch::Session().run(argc, argv);
}
