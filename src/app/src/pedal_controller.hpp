// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/audio/pedal.hpp>
#include <ghostnote/audio/rig_knob.hpp>
#include <ghostnote/core/rig.hpp>

#include "score_document.hpp"
#include <QObject>
#include <QPointer>
#include <QSettings>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <array>
#include <cstdint>
#include <memory>
#include <span>

namespace ghostnote::audio {
class MidiInputPort;
} // namespace ghostnote::audio

/// QML bridge to a foot pedal through MIDI (ADR-0199): listens to the MIDI
/// input chosen, learns which press asks for each action, and says when a
/// press asks for one. The input and the triggers are kept in the settings
/// for the next start only while `remember` is on (off for checks and
/// screenshots), and read when it turns on; the input opens only once one is
/// chosen, so the window starts without touching MIDI hardware.
///
/// A controller (or a pitch bend, or a channel pressure) may instead move a
/// macro of the rig in force at the caret's track (ADR-0441): its values reach
/// the document through ScoreDocument::previewRig() as a macro being dragged
/// does, heard at once, never written and never an undo step. A pedal has no
/// mouse-up, so the macro is held until: the caret goes to another rig's
/// stretch or another track, or the rig or its macro goes; another song is
/// opened; an audition starts; the input closes; the assignment goes or its
/// source is taken by another; or the macro is turned by hand (the hand wins,
/// and the pedal picks it up again at its next movement). The messages of one
/// poll make one change a macro, the last. Settings of the player's machine,
/// kept with the presses'.
class PedalController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(bool remember READ remember WRITE setRemember NOTIFY rememberChanged)
    /// The MIDI inputs connected when refreshInputs() last looked: each
    /// {name, id}.
    Q_PROPERTY(QVariantList inputs READ inputs NOTIFY inputsChanged)
    /// The id of the input listened to; empty for none.
    Q_PROPERTY(QString input READ input WRITE setInput NOTIFY inputChanged)
    Q_PROPERTY(bool listening READ listening NOTIFY inputChanged)
    /// The name of the input listened to; empty when none is.
    Q_PROPERTY(QString inputName READ inputName NOTIFY inputChanged)
    /// The action the next press is learned for ("play-pause", "next-page",
    /// "previous-page"), or "macro:<slot>" for the macro the next movement of a
    /// controller is learned for; empty when none is.
    Q_PROPERTY(QString learning READ learning NOTIFY learningChanged)
    /// Each action's trigger as text ("cc 64 ch 1"), empty when none presses
    /// it.
    Q_PROPERTY(QVariantMap triggers READ triggers NOTIFY triggersChanged)
    /// Why the input chosen is not listened to; empty when it is.
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY inputChanged)
    /// The document whose rig the pedal's values move.
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    /// Whether a rig is being auditioned: no macro moves while it is.
    Q_PROPERTY(bool auditioning READ auditioning WRITE setAuditioning NOTIFY auditioningChanged)
    /// The macros the dialog lists, one map each, for the slots the rig at the
    /// caret has a macro in or a controller is learned for: `slot`, `name`
    /// (of the macro; empty when the rig has none there), `controller` ("cc 74
    /// ch 1", empty for none), `heel` and `toe` (the macro's value in whole
    /// percent at each end of the pedal), `inverted`, `held` (the pedal's
    /// value is what plays) and `problem` (why it moves nothing; empty when
    /// it does).
    Q_PROPERTY(QVariantList macros READ macros NOTIFY macrosChanged)
    /// The slots the pedal holds, a bit each from slot 0.
    Q_PROPERTY(int heldSlots READ heldSlots NOTIFY macroValuesChanged)
    /// Counts each time a macro's range changed, for the readers of
    /// macroHeel() and macroToe().
    Q_PROPERTY(int rangeVersion READ rangeVersion NOTIFY macroRangesChanged)
    /// Each slot's value from 0 to 1, in the order of the slots: the pedal's
    /// while it is held, else the macro's in the rig.
    Q_PROPERTY(QVariantList macroValues READ macroValues NOTIFY macroValuesChanged)
    /// Why no macro moves, whatever the slot: no song, no rig at the caret's
    /// track, an audition on; empty when they may.
    Q_PROPERTY(QString macroProblem READ macroProblem NOTIFY macrosChanged)

public:
    /// How often the input's messages are read while it is open.
    static constexpr int kPollMilliseconds = 15;

    explicit PedalController(QObject* parent = nullptr);
    ~PedalController() override;
    PedalController(const PedalController&) = delete;
    PedalController& operator=(const PedalController&) = delete;
    PedalController(PedalController&&) = delete;
    PedalController& operator=(PedalController&&) = delete;

    /// Keeps the settings in `file` instead of the user's (for tests); set
    /// before `remember`.
    void setSettingsFile(const QString& file) { settingsFile_ = file; }
    [[nodiscard]] bool remember() const noexcept { return remember_; }
    void setRemember(bool remember);
    [[nodiscard]] QVariantList inputs() const { return inputs_; }
    [[nodiscard]] QString input() const { return input_; }
    /// Listens to the input `id` from now on, none when empty.
    void setInput(const QString& id);
    [[nodiscard]] bool listening() const;
    [[nodiscard]] QString inputName() const;
    [[nodiscard]] QString learning() const { return learning_; }
    [[nodiscard]] QVariantMap triggers() const;
    [[nodiscard]] QString errorMessage() const { return errorMessage_; }

    [[nodiscard]] ghostnote::app::ScoreDocument* document() const noexcept {
        return document_.data();
    }
    void setDocument(ghostnote::app::ScoreDocument* document);
    [[nodiscard]] bool auditioning() const noexcept { return auditioning_; }
    void setAuditioning(bool auditioning);
    [[nodiscard]] QVariantList macros() const;
    [[nodiscard]] QVariantList macroValues() const;
    [[nodiscard]] int heldSlots() const noexcept;
    [[nodiscard]] int rangeVersion() const noexcept { return rangeVersion_; }
    /// The value in whole percent the macro in `slot` has with the pedal up
    /// and down: 0 and 100 for a slot with no controller.
    Q_INVOKABLE [[nodiscard]] int macroHeel(int slot) const;
    Q_INVOKABLE [[nodiscard]] int macroToe(int slot) const;
    [[nodiscard]] QString macroProblem() const;

    /// Looks again for the MIDI inputs connected, and opens the input chosen
    /// if it was not.
    Q_INVOKABLE void refreshInputs();
    /// The next press is bound to `action`, in place of what pressed it.
    Q_INVOKABLE void learn(const QString& action);
    Q_INVOKABLE void cancelLearning();
    /// Nothing presses `action` any more.
    Q_INVOKABLE void clear(const QString& action);
    /// The next movement of a controller, a pitch bend or a pressure moves the
    /// macro in `slot` (0 to 7), over the whole range or the one it had, in
    /// place of what moved it and of what that source did before.
    Q_INVOKABLE void learnMacro(int slot);
    /// Nothing moves the macro in `slot` any more: it is let go.
    Q_INVOKABLE void clearMacro(int slot);
    /// The macro in `slot` has the value `heel` (whole percent, 0 to 100) with
    /// the pedal up and `toe` with it down; a toe below the heel inverts it.
    Q_INVOKABLE void setMacroRange(int slot, int heel, int toe);

    /// One message from the pedal: learned while learning, else the action
    /// it asks for, if any, is said by pressed(), or the macro it moves is
    /// held at its value.
    void receive(const ghostnote::audio::MidiMessage& message);
    /// The messages of one poll: the last value of each macro makes one change.
    void receive(std::span<const ghostnote::audio::MidiMessage> messages);

    /// Whether the pedal holds the macro in `slot` through the document.
    [[nodiscard]] bool holds(int slot) const noexcept;

signals:
    void rememberChanged();
    void inputsChanged();
    void inputChanged();
    void learningChanged();
    void triggersChanged();
    void documentChanged();
    void auditioningChanged();
    /// The macros listed, what they move and why they do not changed.
    void macrosChanged();
    /// A pedal moved a macro, or the rig did.
    void macroValuesChanged();
    /// The range of a macro changed or came from the settings.
    void macroRangesChanged();
    /// A press asked for `action`: "play-pause", "next-page" or
    /// "previous-page".
    void pressed(const QString& action);

private:
    static constexpr std::size_t kMacros = ghostnote::core::kMaxMacros;

    /// What a macro's slot reaches now.
    enum class Why : std::uint8_t { None, NoSong, NoRig, Audition, NoMacro };
    /// The rig in force at the caret: its track and the rig, null for none.
    struct Place {
        Why why = Why::NoSong;
        std::size_t track = 0;
        const ghostnote::core::Rig* rig = nullptr;
    };
    /// What one slot reaches: the macro of the rig, if it has one, and the
    /// knob that holds it.
    struct Reach {
        Why why = Why::NoSong;
        ghostnote::audio::RigKnob knob{};
        const ghostnote::core::RigMacro* macro = nullptr;
    };
    struct Held {
        ghostnote::audio::RigKnob knob{};
        double value = 0.0;
        bool active = false;
    };

    void poll();
    void open();
    void save() const;
    [[nodiscard]] std::unique_ptr<QSettings> openSettings() const;
    /// Takes `message` in: a learning, a press, or a value kept for flush().
    void accept(const ghostnote::audio::MidiMessage& message);
    /// Hands the values kept since the last call to the document, one change
    /// a macro.
    void flush();
    [[nodiscard]] Place placeNow() const;
    [[nodiscard]] Reach reachOf(std::size_t slot) const;
    [[nodiscard]] static QString problemText(Why why);
    void hold(std::size_t slot, double value, const ghostnote::audio::RigKnob& knob);
    void letGo(std::size_t slot);
    void letAllGo();
    /// Lets go of the macros whose knob is not what the caret reaches now, or
    /// whose source is gone, and tells the dialog.
    void recheck(bool force);
    /// Tells the readers of the macros' lines and values that they changed.
    void rangesChanged();
    /// The document handed a knob to playback: if a hand holds a macro the
    /// pedal does, the hand wins.
    void handTurned();

    QPointer<ghostnote::app::ScoreDocument> document_;
    std::array<Held, kMacros> held_{};
    std::array<double, kMacros> pending_{};
    std::array<double, kMacros> last_{}; // the macro's value the pedal last set
    std::uint8_t pendingSlots_ = 0;      // the slots of pending_ waiting for flush()
    // What the macros' lines last said about the caret: only a change of it
    // makes them again, as the caret moves along a rig's stretch.
    struct Shown {
        Why why = Why::NoSong;
        std::size_t track = 0;
        ghostnote::core::RigId rig = 0;
    };
    Shown shown_{};
    int rangeVersion_ = 0;
    bool sending_ = false; // our own previewRig() is being heard
    bool auditioning_ = false;

    std::unique_ptr<ghostnote::audio::MidiInputPort> port_; // made when first needed
    ghostnote::audio::PedalMap map_;
    QTimer poll_;
    QVariantList inputs_;
    QString input_;
    QString learning_;
    QString errorMessage_;
    QString settingsFile_;
    bool remember_ = false;
};
