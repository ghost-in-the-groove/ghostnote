// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/chat/tools.hpp>

#include "score_document.hpp"
#include <QObject>
#include <QPointer>

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class AudioController;

namespace ghostnote::app {

class DocumentSet;

/// One conversation on the window thread. A turn belongs to the score
/// shown when it started, even if the player switches tabs (ADR-0452).
class ChatHost : public QObject, public chat::Host {
public:
    using Permission = std::function<bool(const chat::ToolRequest&)>;
    using FileDialog = std::function<bool(const QString& action, const QString& format)>;
    /// Ask the player for a file in the existing window dialogs.
    void setFileDialog(FileDialog dialog) { fileDialog_ = std::move(dialog); }
    explicit ChatHost(DocumentSet& documents, AudioController* audio = nullptr,
                      Permission allow = {});

    void beginTurn(std::string_view request);
    /// Also used when stopped. Keeps the latest step available for undo.
    void finishTurn() noexcept { active_ = false; }
    /// False when some of the turn's work had to stay to preserve another edit.
    [[nodiscard]] bool failTurn();
    [[nodiscard]] bool turnEdited() const noexcept { return run_.revision != 0; }
    void forgetUndo() { undoTarget_.clear(); }
    [[nodiscard]] bool canUndoTurn() const;
    [[nodiscard]] bool undoTurn();
    [[nodiscard]] std::span<const steps::MeasureSpan> lastMeasures() const {
        return measures_ ? std::span<const steps::MeasureSpan>(*measures_)
                         : std::span<const steps::MeasureSpan>{};
    }

    [[nodiscard]] const core::Song& song() const override;
    [[nodiscard]] steps::StepState stepState() const override;
    [[nodiscard]] std::vector<core::Song> sources() const override;
    [[nodiscard]] std::string undoName() const override { return name_; }
    [[nodiscard]] std::string selection() const override;
    [[nodiscard]] std::string viewName() const override;
    [[nodiscard]] bool allow(const chat::ToolRequest& request) const override;
    void apply(std::unique_ptr<core::Command> change,
               std::span<const steps::MeasureSpan> measures) override;
    chat::Reply window(std::string_view tool, std::string_view arguments) override;

private:
    [[nodiscard]] ScoreDocument& current() const;

    DocumentSet& documents_;
    QPointer<AudioController> audio_;
    Permission permission_;
    FileDialog fileDialog_;
    QPointer<ScoreDocument> target_;
    std::uint64_t documentNumber_ = 0;
    ScoreDocument::EditRun run_;
    bool active_ = false;
    std::string name_ = "Chat: edit";
    std::shared_ptr<ScoreDocument::Highlights> measures_;
    QPointer<ScoreDocument> undoTarget_;
    std::uint64_t undoDocument_ = 0;
    std::uint64_t undoRevision_ = 0;
    QMetaObject::Connection rangeEnd_;
};

} // namespace ghostnote::app
