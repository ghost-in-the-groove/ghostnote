// SPDX-License-Identifier: AGPL-3.0-or-later
#include <QGuiApplication>
#include <QQuickWindow>
#include <catch2/catch_test_macros.hpp>
#include <graphics_backend.hpp>

using ghostnote::app::formatGraphicsBackend;
using ghostnote::app::graphicsApiName;
using ghostnote::app::graphicsBackendLine;

TEST_CASE("Qt Quick graphics APIs map to human-readable backend names", "[app][graphics]") {
    CHECK(graphicsApiName(QSGRendererInterface::Direct3D11) == QStringLiteral("Direct3D 11"));
    CHECK(graphicsApiName(QSGRendererInterface::Direct3D12) == QStringLiteral("Direct3D 12"));
    CHECK(graphicsApiName(QSGRendererInterface::Metal) == QStringLiteral("Metal"));
    CHECK(graphicsApiName(QSGRendererInterface::OpenGL) == QStringLiteral("OpenGL"));
    CHECK(graphicsApiName(QSGRendererInterface::Vulkan) == QStringLiteral("Vulkan"));
    CHECK(graphicsApiName(QSGRendererInterface::Software) == QStringLiteral("Software"));
    CHECK(graphicsApiName(QSGRendererInterface::OpenVG) == QStringLiteral("OpenVG"));
    CHECK(graphicsApiName(QSGRendererInterface::Null) == QStringLiteral("Null"));
    CHECK(graphicsApiName(QSGRendererInterface::Unknown) == QStringLiteral("Unknown"));
}

TEST_CASE("Graphics backend lines include the API name and QPA platform", "[app][graphics]") {
    CHECK(formatGraphicsBackend(QSGRendererInterface::Direct3D11, QStringLiteral("windows")) ==
          QStringLiteral("graphics-backend: Direct3D 11 (windows)"));
    CHECK(formatGraphicsBackend(QSGRendererInterface::Metal, QStringLiteral("cocoa")) ==
          QStringLiteral("graphics-backend: Metal (cocoa)"));
    CHECK(formatGraphicsBackend(QSGRendererInterface::OpenGL, QStringLiteral("xcb")) ==
          QStringLiteral("graphics-backend: OpenGL (xcb)"));
    CHECK(formatGraphicsBackend(QSGRendererInterface::Software, QStringLiteral("offscreen")) ==
          QStringLiteral("graphics-backend: Software (offscreen)"));
    CHECK(formatGraphicsBackend(QSGRendererInterface::Unknown, QString()) ==
          QStringLiteral("graphics-backend: Unknown (unknown)"));
}

TEST_CASE("Querying a window formats its backend with the active platform name",
          "[app][graphics]") {
    const QString platform = QGuiApplication::platformName();
    REQUIRE_FALSE(platform.isEmpty());
    CHECK(graphicsBackendLine(nullptr, QSGRendererInterface::Direct3D11) ==
          QStringLiteral("graphics-backend: Direct3D 11 (%1)").arg(platform));

    QQuickWindow window;
    const QString line = graphicsBackendLine(&window, QSGRendererInterface::Software);
    CHECK(line.startsWith(QStringLiteral("graphics-backend: ")));
    CHECK(line.endsWith(QStringLiteral(" (%1)").arg(platform)));
}
