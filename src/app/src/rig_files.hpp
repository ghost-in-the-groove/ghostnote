// SPDX-License-Identifier: AGPL-3.0-or-later
// The captures and cabinet responses a rig carries as the window loads,
// describes, edits and finds them again (ADR-0441, section 7, ADR-0447): a
// file chosen or dropped is read on a worker (AssetLoader) and only a ready
// asset reaches the interface's thread, which makes the edit, one undo step;
// the open capture's or cabinet's block says what its files are.
#pragma once

#include "asset_loader.hpp"
#include "audio_controller.hpp"
#include "score_document.hpp"
#include <QList>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::audio {
class CostStore;
}

namespace ghostnote::app {

class RigEditor;

/// The files of the rig a RigEditor shows (QML `RigFiles`).
///
/// Loading. A file is asked for by a choice from a dialog or a drop, and is
/// read, hashed, checked and described on the one worker; a second asked for
/// replaces one that still waits. The answer is used only when the song it was
/// asked for is still the one open, and the block still there: otherwise it is
/// dropped, and the notice says so. Dropped on a block's view it goes into the
/// block (a missing file of it first, then a second response of a cabinet);
/// from a place of the strip, or dropped elsewhere on the tab, it makes a new
/// block of its kind where it belongs, put in at once when chosen from a place
/// and offered when dropped. Every refusal has its reason, in the player's
/// words, in notice().
///
/// What it shows. Only while a capture's or a cabinet's block is open in the
/// editor: its files, each with what the song says of it (name, author,
/// licence, missing or here) and, read from the bytes on the worker, what it
/// is (a capture's gear and tone type, whether it plays two sizes; a
/// response's length, rate and channels, and its frequency response), the size
/// a capture plays and why, and the response the cabinet plays. Nothing is
/// read, described or kept while no such block is open.
class RigFiles : public QObject {
    Q_OBJECT
    QML_ELEMENT
public:
    /// What core says of a built-in cabinet, in the window's language: core has
    /// no translations, so the words it writes are looked up here as written.
    [[nodiscard]] static QString cabinetDescription(const std::string& words);
    /// The words of the built-in cabinets that the translation files hold.
    [[nodiscard]] static QStringList cabinetWords();

private:
    Q_PROPERTY(QObject* editor READ editor WRITE setEditor NOTIFY editorChanged)
    /// The audio controller whose timings say the size a capture plays.
    Q_PROPERTY(AudioController* audio READ audio WRITE setAudio NOTIFY editorChanged)
    /// Whether the editor has a capture's or a cabinet's block open, and which:
    /// "capture", "cabinet" or empty.
    Q_PROPERTY(bool active READ active NOTIFY filesChanged)
    Q_PROPERTY(QString kind READ kind NOTIFY filesChanged)
    /// The open block's files in their order, each a map (see files()).
    Q_PROPERTY(QVariantList files READ files NOTIFY filesChanged)
    /// What a capture block plays: a map of `size`, `why`, `quality`,
    /// `twoSizes` and `known` (whether its file has been read).
    Q_PROPERTY(QVariantMap capture READ capture NOTIFY filesChanged)
    /// What a cabinet block plays: `blend` (%), `mix` (dB at the curve's steps,
    /// empty until read or for one response), `first` and `step` (the steps'
    /// first frequency and size in octaves), `most` (files a cabinet takes).
    Q_PROPERTY(QVariantMap cabinet READ cabinet NOTIFY filesChanged)
    /// Whether a file is being read, or the open block's files are.
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(bool describing READ describing NOTIFY loadingChanged)
    /// What went wrong with the last file, or what was not used; empty for
    /// nothing.
    Q_PROPERTY(QString notice READ notice NOTIFY noticeChanged)
    /// A file dropped on the tab and ready, waiting for the player to say
    /// whether it goes into a new block: a map of `kind`, `name` and `where`;
    /// empty for none.
    Q_PROPERTY(QVariantMap offer READ offer NOTIFY offerChanged)
    /// A file given to find another, that is not it: a map of `name`, `hash`
    /// (its first digits), `wantedName`, `wantedHash`; empty for none. Used
    /// only if the player says so (useDifferent()).
    Q_PROPERTY(QVariantMap difference READ difference NOTIFY offerChanged)
    /// How many places of the song miss a file.
    Q_PROPERTY(int missing READ missing NOTIFY filesChanged)
    /// The shown rig's blocks that miss a file, by identifier (as text), each
    /// with the name of the first file it misses: what a card says as
    /// "Missing: name".
    Q_PROPERTY(QVariantMap missingNames READ missingNames NOTIFY missingNamesChanged)

public:
    explicit RigFiles(QObject* parent = nullptr);
    ~RigFiles() override;

    /// The RigEditor whose rig it loads files into (a QObject here, so that
    /// the editor can hold the files it is the editor of).
    [[nodiscard]] QObject* editor() const noexcept;
    void setEditor(QObject* editor);
    [[nodiscard]] AudioController* audio() const noexcept { return audio_; }
    void setAudio(AudioController* audio);

    [[nodiscard]] bool active() const noexcept { return active_; }
    [[nodiscard]] QString kind() const;
    [[nodiscard]] QVariantList files() const { return files_; }
    [[nodiscard]] QVariantMap capture() const { return capture_; }
    [[nodiscard]] QVariantMap cabinet() const { return cabinet_; }
    [[nodiscard]] bool loading() const noexcept { return ask_.has_value(); }
    [[nodiscard]] bool describing() const noexcept { return describing_; }
    [[nodiscard]] QString notice() const { return notice_; }
    [[nodiscard]] QVariantMap offer() const;
    [[nodiscard]] QVariantMap difference() const;
    [[nodiscard]] int missing() const noexcept { return missing_; }
    [[nodiscard]] QVariantMap missingNames() const { return missingNames_; }

    /// Puts the file at `url` into file place `slot` of the open block: its
    /// place when there is one, or one past the last for another. A missing
    /// file's place is found rather than replaced, see find(). False when
    /// there is no such block or no local file.
    Q_INVOKABLE bool choose(int slot, const QUrl& url);
    /// Find... for a missing file: the file at `url` goes by itself into every
    /// block of the song that misses it, one step. A file that is another is
    /// named as different and held until useDifferent() or dismissNotice().
    Q_INVOKABLE bool find(int slot, const QUrl& url);
    /// Uses the file held in difference() for the place it was asked for.
    Q_INVOKABLE void useDifferent();
    /// Files dropped: the first goes into the block `block` (0 for none:
    /// offered as a new block). False when nothing was asked for.
    Q_INVOKABLE bool drop(const QList<QUrl>& urls, int block);
    /// The file at `url` as a new block of its kind in section `part` of the
    /// strip (RigEditor's), put in at once.
    Q_INVOKABLE bool chooseNew(int part, const QUrl& url);
    /// Puts the offered file in a new block.
    Q_INVOKABLE void acceptOffer();
    /// Gives up the offer, the held file or the notice.
    Q_INVOKABLE void dismissOffer();
    Q_INVOKABLE void dismissNotice();
    /// Says what file `slot` is called, who made it or its licence (`field`
    /// "name", "author" or "licence"), one undo step each. Said while another
    /// block or song takes the place of the one shown (leaving()), it is of the
    /// one shown until then, and kept once the change is over.
    Q_INVOKABLE bool describe(int slot, const QString& field, const QString& text);
    /// Takes file `slot` away from the open block.
    Q_INVOKABLE bool remove(int slot);
    /// What goes with the rig shown when it is saved to share: its files by
    /// name, each with its licence or "Licence not stated"; empty for a rig
    /// with no file here.
    Q_INVOKABLE [[nodiscard]] QString carriedText() const;

    /// The loader, for the tests that wait for it.
    [[nodiscard]] AssetLoader* loader() const noexcept { return loader_.get(); }
    /// The last facts the worker gave for the open block, and how long.
    [[nodiscard]] std::int64_t lastDescribeMicros() const noexcept { return lastDescribeMicros_; }
    [[nodiscard]] std::int64_t lastLoadMicros() const noexcept { return lastLoadMicros_; }

signals:
    /// Another block or song, or none, is about to take the place of the one
    /// shown: what was typed of its files is to be kept now (describe()).
    void leaving();
    void editorChanged();
    void filesChanged();
    void loadingChanged();
    void noticeChanged();
    void offerChanged();
    void missingNamesChanged();

private:
    // What a file asked for is for.
    enum class Aim : std::uint8_t { Slot, Find, NewBlock, OfferBlock };
    struct Ask {
        std::uint64_t request = 0;
        Aim aim = Aim::Slot;
        std::size_t track = 0;
        std::uint64_t number = 0; // the track's (trackNumbers()), to find it again
        core::RigId rig = 0;
        core::RigBlockId block = 0;
        std::size_t slot = 0;
        core::EffectKind kind = core::EffectKind::Cabinet;
        int part = 0;
        std::uint64_t epoch = 0;
    };
    struct Held {
        std::shared_ptr<const core::Asset> asset;
        std::size_t track = 0;
        std::uint64_t number = 0;
        core::RigId rig = 0;
        core::RigBlockId block = 0;
        std::size_t slot = 0;
        core::EffectKind kind = core::EffectKind::Cabinet;
        int part = 0;
    };

    [[nodiscard]] const core::Song* song() const;
    [[nodiscard]] AssetLoader& worker();
    struct Open {
        std::size_t track = 0;
        const core::Rig* rig = nullptr;
        const core::RigBlock* block = nullptr;
    };
    [[nodiscard]] std::optional<Open> openBlock() const;
    // The block the view shows, whatever the editor has gone to.
    struct Shown {
        QPointer<ScoreDocument> document;
        std::size_t track = 0;
        core::RigId rig = 0;
        core::RigBlockId block = 0;
        std::vector<core::AssetRef> files;

        [[nodiscard]] bool sameBlock(const Shown& other) const {
            return document == other.document && track == other.track && rig == other.rig &&
                   block == other.block;
        }
    };
    [[nodiscard]] std::optional<Shown> blockNow() const;
    /// Follows the editor to the block it has open, after leaving().
    void followOpen();
    bool describeFile(const Shown& shown, int slot, const QString& field, const QString& text);
    [[nodiscard]] bool ask(Ask ask, const QUrl& url, std::optional<core::AssetKind> kind);
    [[nodiscard]] static Ask askFor(Aim aim, std::size_t track, core::RigId rig,
                                    core::RigBlockId block, std::size_t slot, core::EffectKind kind,
                                    int part);
    [[nodiscard]] static Held heldOf(std::shared_ptr<const core::Asset> asset, const Ask& what,
                                     core::EffectKind kind, int part);
    bool run(std::unique_ptr<core::Command> command);
    void refresh();
    void refreshMissingNames();
    [[nodiscard]] QString sizeKey(const Open& open, double rate,
                                  const audio::CostStore* store) const;
    [[nodiscard]] std::pair<QString, QString> sizeOf(const core::Song& held, const Open& open,
                                                     double rate,
                                                     const audio::CostStore* store) const;
    void closeView();
    void requestDescription(const Open& open);
    void setNotice(QString notice);
    void setAsk(std::optional<Ask> ask);
    void onRead(const FileReading& reading);
    void onDescribed(const BlockReading& reading);
    void connectDocument();
    /// What waits for the player, or was said, of the song that was.
    void forgetAnswers();
    /// Where the track with `number` stands now; past the last for one removed.
    [[nodiscard]] std::size_t trackNow(std::uint64_t number) const;
    [[nodiscard]] QVariantMap fileMap(const Open& open, std::size_t slot) const;
    [[nodiscard]] QVariantMap captureMap(const Open& open) const;
    [[nodiscard]] QString descriptionKey(const Open& open) const;
    [[nodiscard]] const core::RigBlock* blockOf(const Ask& what, const core::Rig** rig) const;
    [[nodiscard]] std::optional<core::RigBlockId> blockBefore(const core::Rig& rig,
                                                              core::EffectKind kind) const;
    bool addBlockWith(const Held& held);

    QPointer<RigEditor> editor_;
    QPointer<ScoreDocument> document_;
    QPointer<AudioController> audio_;
    std::unique_ptr<AssetLoader> loader_;
    bool active_ = false;
    std::optional<Shown> shown_;
    bool leaving_ = false; ///< leaving() is being told
    QVariantList files_;
    QVariantMap capture_;
    QVariantMap cabinet_;
    int missing_ = 0;
    QVariantMap missingNames_;
    std::optional<Ask> ask_;
    std::uint64_t epoch_ = 1;
    QString notice_;
    std::optional<Held> offered_;
    std::optional<Held> different_;
    QString differentWanted_;
    QString differentWantedHash_;
    // What the worker said of the open block's files, for the files it says.
    bool describing_ = false;
    std::uint64_t describeRequest_ = 0;
    QString describeKey_;
    mutable QString sizeKey_; ///< what sizeShown_ was worked out for
    mutable std::pair<QString, QString> sizeShown_;
    QString describedKey_;
    BlockReading described_;
    std::int64_t lastDescribeMicros_ = 0;
    std::int64_t lastLoadMicros_ = 0;
};

} // namespace ghostnote::app
