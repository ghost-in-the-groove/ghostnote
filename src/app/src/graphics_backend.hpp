// SPDX-License-Identifier: AGPL-3.0-or-later
// Reports the graphics API Qt Quick chose and the Qt platform plugin in use.
#pragma once

#include <QSGRendererInterface>
#include <QString>

class QQuickWindow;

namespace ghostnote::app {

/// Human-readable name for Qt Quick's `QSGRendererInterface::GraphicsApi`.
[[nodiscard]] QString graphicsApiName(QSGRendererInterface::GraphicsApi api);

/// Formats the canonical `graphics-backend: <api> (<platform>)` line.
[[nodiscard]] QString formatGraphicsBackend(QSGRendererInterface::GraphicsApi api,
                                            const QString& platformName);

/// Queries `window`'s renderer interface (falling back to `fallbackApi` when
/// unavailable or `Unknown`) and `QGuiApplication::platformName()`, returning
/// the canonical `graphics-backend:` line.
[[nodiscard]] QString
graphicsBackendLine(const QQuickWindow* window,
                    QSGRendererInterface::GraphicsApi fallbackApi = QSGRendererInterface::Unknown);

} // namespace ghostnote::app
