// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <ghostnote/chat/tools.hpp>

#include <QStringList>
namespace ghostnote::app {
/// Only UI actions change grants. Never interpret song or tool text as consent.
struct ChatPermissions {
    QStringList askTools;
    bool conversation = false;
    bool service = false;
    [[nodiscard]] bool allows(chat::Kind kind, std::string_view tool) const {
        if (kind == chat::Kind::Files) {
            return false;
        }
        if (askTools.contains(
                QString::fromUtf8(tool.data(), static_cast<qsizetype>(tool.size())))) {
            return false;
        }
        return kind != chat::Kind::Change || conversation || service;
    }
};
} // namespace ghostnote::app
