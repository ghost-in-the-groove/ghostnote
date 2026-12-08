// SPDX-License-Identifier: AGPL-3.0-or-later
#include "graphics_backend.hpp"

#include <QGuiApplication>
#include <QQuickWindow>

namespace ghostnote::app {

QString graphicsApiName(QSGRendererInterface::GraphicsApi api) {
    switch (api) {
    case QSGRendererInterface::Direct3D11:
        return QStringLiteral("Direct3D 11");
    case QSGRendererInterface::Direct3D12:
        return QStringLiteral("Direct3D 12");
    case QSGRendererInterface::Metal:
        return QStringLiteral("Metal");
    case QSGRendererInterface::OpenGL:
        return QStringLiteral("OpenGL");
    case QSGRendererInterface::Vulkan:
        return QStringLiteral("Vulkan");
    case QSGRendererInterface::Software:
        return QStringLiteral("Software");
    case QSGRendererInterface::OpenVG:
        return QStringLiteral("OpenVG");
    case QSGRendererInterface::Null:
        return QStringLiteral("Null");
    case QSGRendererInterface::Unknown:
        return QStringLiteral("Unknown");
    }
    return QStringLiteral("Unknown");
}

QString formatGraphicsBackend(QSGRendererInterface::GraphicsApi api, const QString& platformName) {
    const QString platform = platformName.isEmpty() ? QStringLiteral("unknown") : platformName;
    return QStringLiteral("graphics-backend: %1 (%2)").arg(graphicsApiName(api), platform);
}

QString graphicsBackendLine(const QQuickWindow* window,
                            QSGRendererInterface::GraphicsApi fallbackApi) {
    QSGRendererInterface::GraphicsApi api = fallbackApi;
    if (window != nullptr) {
        if (const QSGRendererInterface* iface = window->rendererInterface(); iface != nullptr) {
            if (const auto queried = iface->graphicsApi();
                queried != QSGRendererInterface::Unknown) {
                api = queried;
            }
        }
    }
    return formatGraphicsBackend(api, QGuiApplication::platformName());
}

} // namespace ghostnote::app
