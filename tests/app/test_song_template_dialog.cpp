// SPDX-License-Identifier: AGPL-3.0-or-later
// SongTemplateDialog QML UI, personal template CRUD, file-issue banners,
// keyboard navigation, and AccessibleControls verification.
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>
#include <ghostnote/io/song_template_io.hpp>

#include "accessible_controls.hpp"
#include "song_template_chooser.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QKeyEvent>
#include <QMetaObject>
#include <QObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QUrl>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string_view>

Q_IMPORT_QML_PLUGIN(Ghostnote_AppPlugin)

namespace {

using ghostnote::app::AccessibleControls;
using ghostnote::app::SongTemplateChooser;
using ghostnote::app::tabStops;

QStringList& heardWarnings() {
    static QStringList warnings;
    return warnings;
}

QtMessageHandler& previousHandler() {
    static QtMessageHandler handler = nullptr;
    return handler;
}

void collectWarnings(QtMsgType type, const QMessageLogContext& context, const QString& message) {
    const bool runnerEnvWarning =
        message.startsWith(QStringLiteral("QFontDatabase: Cannot find font directory")) ||
        message.startsWith(QStringLiteral("Populating font family aliases took")) ||
        message.startsWith(QStringLiteral("OpenThemeData() failed")) ||
        message.startsWith(QStringLiteral("QUnifiedTimer::stopAnimationDriver")) ||
        ((message.contains(QStringLiteral("Scroll.qml")) ||
          message.contains(QStringLiteral("Picker.qml"))) &&
         message.contains(QStringLiteral("does not support customization")));
    if (!runnerEnvWarning &&
        (type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg)) {
        heardWarnings().append(message);
    }
    if (previousHandler() != nullptr) {
        previousHandler()(type, context, message);
    }
}

struct WarningScope {
    WarningScope() {
        heardWarnings().clear();
        previousHandler() = qInstallMessageHandler(collectWarnings);
    }
    ~WarningScope() { qInstallMessageHandler(previousHandler()); }
};

template <typename Done>
bool settle(Done done, int timeoutMs = 15000) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

void sendKey(QQuickWindow* window, Qt::Key key, Qt::KeyboardModifiers mods = Qt::NoModifier) {
    QKeyEvent press(QEvent::KeyPress, key, mods);
    QKeyEvent release(QEvent::KeyRelease, key, mods);
    QCoreApplication::sendEvent(window, &press);
    QCoreApplication::sendEvent(window, &release);
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

void writeText(const std::filesystem::path& path, std::string_view content) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    REQUIRE(out.good());
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    out.flush();
    REQUIRE(out.good());
}

ghostnote::core::Song makePersonalTestSong() {
    using namespace ghostnote::core;
    Song song;
    song.info().title = "My Studio Song";
    song.setStartTempo(Tempo(132.0));

    Track guitar = Track::fromPreset(*findInstrumentPreset("electric-guitar"));
    guitar.setName("Lead Guitar");
    guitar.staff(0).setTuning(Tuning::preset("guitar-drop-d"), 0);
    song.addTrack(std::move(guitar));

    Track bass = Track::fromPreset(*findInstrumentPreset("electric-bass"));
    bass.setName("Bass");
    song.addTrack(std::move(bass));

    Rig rig = builtinRigs()[*findBuiltinRig("clean")].rig;
    rig.id = 1;
    const auto customIr = Asset::make({9, 8, 7, 6}, AssetAbout{.kind = AssetKind::ImpulseResponse,
                                                               .extension = "wav",
                                                               .name = "Custom Vintage 4x12",
                                                               .author = "Player",
                                                               .licence = "CC0-1.0"});
    rig.blocks.push_back(RigBlock{
        .id = rig.nextBlock++, .effect = Effect::of(EffectKind::Cabinet), .files = {customIr}});
    song.setRigs(0, {rig});

    song.appendMeasures(4);
    song.measureHeader(0).section = "Intro";
    song.measureHeader(2).section = "Chorus";
    return song;
}

template <typename Predicate>
QQuickItem* findVisibleItem(QQuickItem* parent, Predicate&& pred) {
    if (parent == nullptr || !parent->isVisible()) {
        return nullptr;
    }
    if (pred(parent)) {
        return parent;
    }
    for (QQuickItem* child : parent->childItems()) {
        if (QQuickItem* found = findVisibleItem(child, pred)) {
            return found;
        }
    }
    return nullptr;
}

QQuickItem* findButton(QQuickItem* root, const QString& text) {
    return findVisibleItem(root, [&](const QQuickItem* item) {
        return item->inherits("QQuickAbstractButton") && item->property("text").toString() == text;
    });
}

QQuickItem* findByObjectName(QQuickItem* root, const QString& objectName) {
    return findVisibleItem(
        root, [&](const QQuickItem* item) { return item->objectName() == objectName; });
}

std::string readText(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    REQUIRE(in.good());
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

QQuickItem* findTextField(QQuickItem* root) {
    return findVisibleItem(root, [](const QQuickItem* item) {
        return item->inherits("QQuickTextInput") && !item->property("readOnly").toBool();
    });
}

QQuickItem* findListView(QQuickItem* root) {
    return findVisibleItem(root,
                           [](const QQuickItem* item) { return item->inherits("QQuickListView"); });
}

bool hasVisibleLabelContaining(QQuickItem* root, const QString& needle) {
    return findVisibleItem(root, [&](const QQuickItem* item) {
               return item->inherits("QQuickText") &&
                      item->property("text").toString().contains(needle);
           }) != nullptr;
}

QQuickItem* findTemplateRow(QQuickItem* listView, const QString& templateId) {
    if (listView == nullptr) {
        return nullptr;
    }
    auto* content = listView->property("contentItem").value<QQuickItem*>();
    if (content == nullptr) {
        return nullptr;
    }
    for (QQuickItem* child : content->childItems()) {
        if (child->isVisible() &&
            child->property("modelData").toMap().value(QStringLiteral("id")).toString() ==
                templateId) {
            return child;
        }
    }
    return nullptr;
}

QQuickItem* requireTemplateRow(QObject* dialog, QQuickItem* listView, const QString& templateId) {
    const auto* chooser = dialog->property("chooser").value<SongTemplateChooser*>();
    REQUIRE(chooser != nullptr);
    const QVariantList items = chooser->templates();
    int rowIndex = -1;
    for (int i = 0; i < items.size(); ++i) {
        if (items.at(i).toMap().value(QStringLiteral("id")).toString() == templateId) {
            rowIndex = i;
            break;
        }
    }
    REQUIRE(rowIndex >= 0);
    REQUIRE(QMetaObject::invokeMethod(listView, "positionViewAtIndex", Q_ARG(int, rowIndex),
                                      Q_ARG(int, 0)));
    QQuickItem* row = nullptr;
    REQUIRE(settle([&] {
        row = findTemplateRow(listView, templateId);
        return row != nullptr;
    }));
    return row;
}

void selectTemplateInUi(QQuickWindow* window, QObject* dialog, QQuickItem* listView,
                        const QString& templateId) {
    QQuickItem* row = requireTemplateRow(dialog, listView, templateId);
    row->forceActiveFocus();
    REQUIRE(settle([&] { return row->hasActiveFocus(); }));
    sendKey(window, Qt::Key_Space);
    const auto* chooser = dialog->property("chooser").value<SongTemplateChooser*>();
    REQUIRE(chooser != nullptr);
    REQUIRE(settle([&] { return chooser->selectedTemplateId() == templateId; }));
}

void checkAccessibleClean(QQuickWindow* window) {
    AccessibleControls controls;
    controls.walk(window->contentItem());
    INFO(controls.problems().join(QStringLiteral("\n")).toStdString());
    CHECK(controls.problems().isEmpty());
}

struct DialogFixture {
    QTemporaryDir dir;
    SongTemplateChooser chooser;
    QQmlEngine engine;
    std::unique_ptr<QObject> root;
    QQuickWindow* window = nullptr;
    QObject* dialog = nullptr;
    QQuickItem* dialogContent = nullptr;
    QQuickItem* dialogFooter = nullptr;
    QQuickItem* listView = nullptr;

    void open(bool populateValidPersonal = false, bool populateBrokenFiles = false) {
        REQUIRE(dir.isValid());
        const std::filesystem::path dirPath(dir.path().toStdU16String());

        if (populateValidPersonal) {
            SongTemplateChooser seed;
            seed.setStorageDirectory(dir.path());
            seed.setRemember(true);
            const ghostnote::core::SongTemplateOptions opts{.includeEnsemble = true,
                                                            .includeScoreSetup = true,
                                                            .includeStructure = true,
                                                            .includeSound = true,
                                                            .includeMusic = false};
            REQUIRE(seed.savePersonalTemplateFromSong(makePersonalTestSong(),
                                                      QStringLiteral("Studio Drop D"), opts, {},
                                                      QStringLiteral("Custom studio template")));
        }
        if (populateBrokenFiles) {
            writeText(
                dirPath / "future.ghosttemplate",
                R"({"formatVersion":99,"id":"future","name":"Future","song":{"formatVersion":1}})");
            writeText(dirPath / "broken.ghosttemplate", "{corrupt");
        }

        chooser.setStorageDirectory(dir.path());
        chooser.setRemember(true);

        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import Ghostnote.App

            ApplicationWindow {
                id: win
                width: 900
                height: 700
                visible: true

                required property SongTemplateChooser chooser
                property string lastChosenId: ""

                SongTemplateDialog {
                    id: dialog
                    parent: win.contentItem
                    anchors.centerIn: parent
                    chooser: win.chooser
                    onTemplateChosen: templateId => win.lastChosenId = templateId
                }
                Component.onCompleted: dialog.open()
            }
        )",
                          QUrl());
        INFO(component.errorString().toStdString());
        REQUIRE(component.isReady());

        root.reset(component.createWithInitialProperties(
            {{QStringLiteral("chooser"), QVariant::fromValue(&chooser)}}));
        window = qobject_cast<QQuickWindow*>(root.get());
        REQUIRE(window != nullptr);

        dialog = window->findChild<QObject*>(QStringLiteral("songTemplateDialog"));
        REQUIRE(dialog != nullptr);
        REQUIRE(settle([&] { return dialog->property("opened").toBool(); }));

        dialogContent = dialog->property("contentItem").value<QQuickItem*>();
        dialogFooter = dialog->property("footer").value<QQuickItem*>();
        REQUIRE(dialogContent != nullptr);
        REQUIRE(dialogFooter != nullptr);

        listView = findListView(dialogContent);
        REQUIRE(listView != nullptr);
    }
};

} // namespace

TEST_CASE("SongTemplateDialog lists built-in and personal templates, shows issues, updates "
          "preview, and emits templateChosen",
          "[app][song_templates][accessible]") {
    const WarningScope warnings;
    DialogFixture fx;
    fx.open(/*populateValidPersonal=*/true, /*populateBrokenFiles=*/true);

    // Damaged and unsupported template files render a clear banner without blocking valid ones.
    CHECK(hasVisibleLabelContaining(
        fx.dialogContent, QStringLiteral("Some personal template files could not be loaded:")));
    CHECK(hasVisibleLabelContaining(fx.dialogContent, QStringLiteral("future.ghosttemplate")));
    CHECK(hasVisibleLabelContaining(fx.dialogContent,
                                    QStringLiteral("a newer version of Ghostnote")));
    CHECK(hasVisibleLabelContaining(fx.dialogContent, QStringLiteral("broken.ghosttemplate")));
    CHECK(hasVisibleLabelContaining(fx.dialogContent, QStringLiteral("the file is damaged")));

    // Built-in (11) + personal (1) templates are all listed.
    REQUIRE(fx.chooser.templates().size() == 12);
    CHECK(fx.listView->property("count").toInt() == 12);

    // Initial selection is Blank Score; management actions stay limited to Duplicate.
    CHECK(fx.chooser.selectedTemplateId() == QStringLiteral("blank-score"));
    CHECK(hasVisibleLabelContaining(fx.dialogContent, QStringLiteral("Blank Score")));
    CHECK(findButton(fx.dialogContent, QStringLiteral("Duplicate")) != nullptr);
    CHECK(findButton(fx.dialogContent, QStringLiteral("Rename")) == nullptr);
    CHECK(findButton(fx.dialogContent, QStringLiteral("Remove")) == nullptr);

    // Selecting another built-in template updates preview and section details.
    selectTemplateInUi(fx.window, fx.dialog, fx.listView, QStringLiteral("rock-band"));
    CHECK(hasVisibleLabelContaining(fx.dialogContent, QStringLiteral("Rock Band")));
    CHECK(hasVisibleLabelContaining(fx.dialogContent, QStringLiteral("Sections:")));
    CHECK(findButton(fx.dialogContent, QStringLiteral("Rename")) == nullptr);
    checkAccessibleClean(fx.window);

    // Selecting the personal template reveals Rename/Remove, custom details, and optional sound
    // warnings.
    const QString personalId =
        fx.chooser.personalTemplates().front().toMap().value(QStringLiteral("id")).toString();
    selectTemplateInUi(fx.window, fx.dialog, fx.listView, personalId);
    CHECK(hasVisibleLabelContaining(fx.dialogContent, QStringLiteral("Studio Drop D")));
    CHECK(hasVisibleLabelContaining(fx.dialogContent, QStringLiteral("Custom studio template")));
    CHECK(hasVisibleLabelContaining(fx.dialogContent, QStringLiteral("Lead Guitar, Bass")));
    CHECK(hasVisibleLabelContaining(fx.dialogContent, QStringLiteral("Optional sound notices")));
    CHECK(hasVisibleLabelContaining(
        fx.dialogContent,
        QStringLiteral("Missing optional sound: Lead Guitar / Clean: Custom Vintage 4x12")));
    CHECK(findButton(fx.dialogContent, QStringLiteral("Duplicate")) != nullptr);
    CHECK(findButton(fx.dialogContent, QStringLiteral("Rename")) != nullptr);
    CHECK(findButton(fx.dialogContent, QStringLiteral("Remove")) != nullptr);
    checkAccessibleClean(fx.window);

    // Accepting the dialog emits templateChosen with the selected template id.
    QQuickItem* okBtn = findButton(fx.dialogFooter, QStringLiteral("OK"));
    REQUIRE(okBtn != nullptr);
    REQUIRE(QMetaObject::invokeMethod(okBtn, "clicked"));
    REQUIRE(settle([&] {
        return !fx.dialog->property("visible").toBool() &&
               fx.root->property("lastChosenId").toString() == personalId;
    }));

    INFO(heardWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(heardWarnings().isEmpty());
}

TEST_CASE("SongTemplateDialog manages personal template CRUD and confirmation states",
          "[app][song_templates][personal_templates][accessible]") {
    const WarningScope warnings;
    DialogFixture fx;
    fx.open();

    // 1. Duplicate a built-in template through the UI button.
    selectTemplateInUi(fx.window, fx.dialog, fx.listView, QStringLiteral("rock-band"));
    QQuickItem* duplicateBtn = findButton(fx.dialogContent, QStringLiteral("Duplicate"));
    REQUIRE(duplicateBtn != nullptr);
    REQUIRE(QMetaObject::invokeMethod(duplicateBtn, "clicked"));
    REQUIRE(settle([&] { return fx.chooser.personalTemplates().size() == 1; }));
    // The keys stay on the template copied, and do not go back to the first.
    const auto rowOfChosen = [&] {
        const QVariantList templates = fx.chooser.templates();
        const auto chosen = std::ranges::find_if(templates, [&](const QVariant& item) {
            return item.toMap().value(QStringLiteral("id")).toString() ==
                   fx.chooser.selectedTemplateId();
        });
        return static_cast<int>(chosen - templates.begin());
    };
    CHECK(rowOfChosen() > 0);
    CHECK(fx.listView->property("currentIndex").toInt() == rowOfChosen());

    const QString copyId =
        fx.chooser.personalTemplates().front().toMap().value(QStringLiteral("id")).toString();
    selectTemplateInUi(fx.window, fx.dialog, fx.listView, copyId);
    CHECK(hasVisibleLabelContaining(fx.dialogContent, QStringLiteral("Rock Band (Copy)")));

    // 2. Inline rename flow: open, verify AccessibleControls, cancel, reopen, and save.
    QQuickItem* renameBtn = findButton(fx.dialogContent, QStringLiteral("Rename"));
    REQUIRE(renameBtn != nullptr);
    REQUIRE(QMetaObject::invokeMethod(renameBtn, "clicked"));
    REQUIRE(settle([&] { return fx.dialog->property("renaming").toBool(); }));

    QQuickItem* renameField = findTextField(fx.dialogContent);
    QQuickItem* saveNameBtn = findButton(fx.dialogContent, QStringLiteral("Save name"));
    REQUIRE(renameField != nullptr);
    REQUIRE(saveNameBtn != nullptr);
    checkAccessibleClean(fx.window);

    // Cancel leaves the name untouched.
    QQuickItem* cancelRenameBtn = findButton(fx.dialogContent, QStringLiteral("Cancel"));
    REQUIRE(cancelRenameBtn != nullptr);
    REQUIRE(QMetaObject::invokeMethod(cancelRenameBtn, "clicked"));
    REQUIRE(settle([&] { return !fx.dialog->property("renaming").toBool(); }));
    CHECK(fx.chooser.previewTemplate(copyId).value(QStringLiteral("name")).toString() ==
          QStringLiteral("Rock Band (Copy)"));

    // Save a new name via the UI.
    REQUIRE(QMetaObject::invokeMethod(renameBtn, "clicked"));
    REQUIRE(settle([&] { return fx.dialog->property("renaming").toBool(); }));
    renameField = findTextField(fx.dialogContent);
    saveNameBtn = findButton(fx.dialogContent, QStringLiteral("Save name"));
    REQUIRE(renameField != nullptr);
    REQUIRE(saveNameBtn != nullptr);
    renameField->setProperty("text", QStringLiteral("Studio Band"));
    REQUIRE(QMetaObject::invokeMethod(saveNameBtn, "clicked"));
    REQUIRE(settle([&] {
        return !fx.dialog->property("renaming").toBool() &&
               fx.chooser.previewTemplate(copyId).value(QStringLiteral("name")).toString() ==
                   QStringLiteral("Studio Band");
    }));
    CHECK(hasVisibleLabelContaining(fx.dialogContent, QStringLiteral("Studio Band")));

    // 3. Replace conflict and confirmed replace update the dialog feedback and preview.
    const ghostnote::core::Song replacementSong = makePersonalTestSong();
    const ghostnote::core::SongTemplateOptions opts{.includeEnsemble = true,
                                                    .includeScoreSetup = true,
                                                    .includeStructure = true,
                                                    .includeSound = true,
                                                    .includeMusic = false};
    CHECK_FALSE(fx.chooser.savePersonalTemplateFromSong(
        replacementSong, QStringLiteral("Studio Band"), opts, {},
        QStringLiteral("Needs confirmation"), false));
    REQUIRE(settle([&] { return !fx.chooser.lastError().isEmpty(); }));
    CHECK(hasVisibleLabelContaining(fx.dialogContent, fx.chooser.lastError()));

    REQUIRE(fx.chooser.replacePersonalTemplateFromSong(copyId, replacementSong, opts, {},
                                                       QStringLiteral("Replaced band rig"), true));
    REQUIRE(settle([&] {
        return hasVisibleLabelContaining(fx.dialogContent, QStringLiteral("Replaced band rig"));
    }));
    CHECK(hasVisibleLabelContaining(fx.dialogContent, QStringLiteral("Lead Guitar, Bass")));

    // 4. Destructive delete confirmation flow: prompt, AccessibleControls, cancel, confirm.
    QQuickItem* removeBtn = findButton(fx.dialogContent, QStringLiteral("Remove"));
    REQUIRE(removeBtn != nullptr);
    REQUIRE(QMetaObject::invokeMethod(removeBtn, "clicked"));
    REQUIRE(settle([&] { return fx.dialog->property("confirmingDelete").toBool(); }));
    CHECK(hasVisibleLabelContaining(
        fx.dialogContent,
        QStringLiteral("Remove personal template \"Studio Band\"? Existing songs created from it "
                       "will not change.")));
    checkAccessibleClean(fx.window);
    // What it asks is brought into view, and stays there once its words have
    // wrapped and its buttons have moved down.
    auto* details = fx.dialog->findChild<QQuickItem*>(QStringLiteral("songTemplateDetails"));
    auto* asked = fx.dialog->findChild<QQuickItem*>(QStringLiteral("templateRemoveConfirmation"));
    REQUIRE(details != nullptr);
    REQUIRE(asked != nullptr);
    const auto inView = [&] {
        const QRectF at = asked->mapRectToItem(details, QRectF({}, asked->size()));
        return at.height() > 0 && at.top() >= -0.5 && at.bottom() <= details->height() + 0.5;
    };
    CHECK(settle(inView));
    settle([] { return false; }, 200);
    CHECK(inView());
    const double before = asked->height();
    auto* chosen = findButton(fx.dialogContent, QStringLiteral("Confirm remove"));
    REQUIRE(chosen != nullptr);
    REQUIRE(fx.chooser.renameTemplate(
        fx.chooser.selectedTemplateId(),
        QStringLiteral("Studio Band with the long name that a template of three "
                       "guitars, two basses and a kit of drums ends up with")));
    REQUIRE(settle([&] { return asked->height() > before; }));
    CHECK(settle([&] {
        const QRectF at = chosen->mapRectToItem(details, QRectF({}, chosen->size()));
        return inView() && at.bottom() <= details->height() + 0.5;
    }));
    REQUIRE(
        fx.chooser.renameTemplate(fx.chooser.selectedTemplateId(), QStringLiteral("Studio Band")));

    QQuickItem* cancelDeleteBtn = findButton(fx.dialogContent, QStringLiteral("Cancel"));
    REQUIRE(cancelDeleteBtn != nullptr);
    REQUIRE(QMetaObject::invokeMethod(cancelDeleteBtn, "clicked"));
    REQUIRE(settle([&] { return !fx.dialog->property("confirmingDelete").toBool(); }));
    CHECK(fx.chooser.personalTemplates().size() == 1);

    REQUIRE(QMetaObject::invokeMethod(removeBtn, "clicked"));
    REQUIRE(settle([&] { return fx.dialog->property("confirmingDelete").toBool(); }));
    QQuickItem* confirmRemoveBtn = findButton(fx.dialogContent, QStringLiteral("Confirm remove"));
    REQUIRE(confirmRemoveBtn != nullptr);
    REQUIRE(QMetaObject::invokeMethod(confirmRemoveBtn, "clicked"));
    REQUIRE(settle([&] {
        return !fx.dialog->property("confirmingDelete").toBool() &&
               fx.chooser.personalTemplates().isEmpty() &&
               fx.chooser.selectedTemplateId() == QStringLiteral("blank-score");
    }));
    checkAccessibleClean(fx.window);

    INFO(heardWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(heardWarnings().isEmpty());
}

TEST_CASE("SongTemplateDialog keyboard navigation and focus across template list and actions",
          "[app][song_templates][accessible]") {
    const WarningScope warnings;
    DialogFixture fx;
    fx.open(/*populateValidPersonal=*/true);

    // Tab stops inside the dialog content and footer are non-empty and reachable.
    QQuickItem* popupItem = fx.dialogContent->parentItem();
    REQUIRE(popupItem != nullptr);
    const QList<QQuickItem*> stops = tabStops(popupItem);
    CHECK(stops.size() >= 3);
    checkAccessibleClean(fx.window);

    // Keyboard navigation from a template row in the list updates selection & preview.
    QQuickItem* firstRow =
        requireTemplateRow(fx.dialog, fx.listView, QStringLiteral("blank-score"));
    firstRow->forceActiveFocus();
    REQUIRE(settle([&] { return firstRow->hasActiveFocus(); }));

    // Down arrow moves to the next template row and selects it.
    sendKey(fx.window, Qt::Key_Down);
    REQUIRE(
        settle([&] { return fx.chooser.selectedTemplateId() != QStringLiteral("blank-score"); }));
    const QString secondId = fx.chooser.selectedTemplateId();
    QQuickItem* secondRow = findTemplateRow(fx.listView, secondId);
    REQUIRE(secondRow != nullptr);
    CHECK(secondRow->hasActiveFocus());

    // Up arrow moves back to blank-score.
    sendKey(fx.window, Qt::Key_Up);
    REQUIRE(settle([&] {
        return fx.chooser.selectedTemplateId() == QStringLiteral("blank-score") &&
               firstRow->hasActiveFocus();
    }));

    // Tab reaches another template row and Space/Return selects it without closing the dialog.
    sendKey(fx.window, Qt::Key_Tab);
    REQUIRE(settle([&] { return secondRow->hasActiveFocus(); }));
    sendKey(fx.window, Qt::Key_Space);
    REQUIRE(settle([&] { return fx.chooser.selectedTemplateId() == secondId; }));
    CHECK(fx.dialog->property("visible").toBool());

    // End jumps to the last (personal) template, Return keeps dialog open, Home returns to first.
    const QString personalId =
        fx.chooser.personalTemplates().front().toMap().value(QStringLiteral("id")).toString();
    sendKey(fx.window, Qt::Key_End);
    REQUIRE(settle([&] { return fx.chooser.selectedTemplateId() == personalId; }));
    sendKey(fx.window, Qt::Key_Home);
    REQUIRE(
        settle([&] { return fx.chooser.selectedTemplateId() == QStringLiteral("blank-score"); }));

    QQuickItem* personalRow = requireTemplateRow(fx.dialog, fx.listView, personalId);
    personalRow->forceActiveFocus();
    REQUIRE(settle([&] { return personalRow->hasActiveFocus(); }));
    sendKey(fx.window, Qt::Key_Return);
    REQUIRE(settle([&] { return fx.chooser.selectedTemplateId() == personalId; }));
    CHECK(fx.dialog->property("visible").toBool());

    QQuickItem* renameBtn = findButton(fx.dialogContent, QStringLiteral("Rename"));
    REQUIRE(renameBtn != nullptr);
    REQUIRE(QMetaObject::invokeMethod(renameBtn, "clicked"));
    REQUIRE(settle([&] {
        QQuickItem* field = findTextField(fx.dialogContent);
        return fx.dialog->property("renaming").toBool() && field != nullptr &&
               field->hasActiveFocus();
    }));

    QQuickItem* renameField = findTextField(fx.dialogContent);
    REQUIRE(renameField != nullptr);
    renameField->setProperty("text", QStringLiteral("Keyboard Renamed"));
    sendKey(fx.window, Qt::Key_Return);
    REQUIRE(settle([&] {
        return !fx.dialog->property("renaming").toBool() &&
               fx.chooser.previewTemplate(personalId).value(QStringLiteral("name")).toString() ==
                   QStringLiteral("Keyboard Renamed");
    }));

    // Tab stops include the destructive delete confirmation buttons when visible.
    QQuickItem* removeBtn = findButton(fx.dialogContent, QStringLiteral("Remove"));
    REQUIRE(removeBtn != nullptr);
    REQUIRE(QMetaObject::invokeMethod(removeBtn, "clicked"));
    REQUIRE(settle([&] { return fx.dialog->property("confirmingDelete").toBool(); }));
    const QList<QQuickItem*> confirmStops = tabStops(popupItem);
    QQuickItem* confirmRemoveBtn = findButton(fx.dialogContent, QStringLiteral("Confirm remove"));
    REQUIRE(confirmRemoveBtn != nullptr);
    CHECK(confirmStops.contains(confirmRemoveBtn));
    checkAccessibleClean(fx.window);

    INFO(heardWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(heardWarnings().isEmpty());
}

TEST_CASE("SongTemplateDialog saves open song with IT-10 choices, live preview, overwrite "
          "confirmation, and replace failure preservation",
          "[app][song_templates][personal_templates][accessible]") {
    const WarningScope warnings;
    DialogFixture fx;
    const ghostnote::core::Song sourceSong = makePersonalTestSong();
    fx.chooser.setSourceSong(
        sourceSong, {.viewMode = ghostnote::core::TemplateViewMode::Continuous,
                     .readingDirection = ghostnote::core::TemplateReadingDirection::Horizontal,
                     .showNotation = false,
                     .showTablature = true});
    fx.open();
    const std::filesystem::path dirPath(fx.dir.path().toStdU16String());

    // 1. Mode switch is visible when an open song is attached; switch to "Save as template".
    QQuickItem* modeSwitch =
        findByObjectName(fx.dialogContent, QStringLiteral("templateDialogModeSwitch"));
    REQUIRE(modeSwitch != nullptr);
    REQUIRE(
        QMetaObject::invokeMethod(fx.dialog, "setMode", Q_ARG(QVariant, QStringLiteral("save"))));
    REQUIRE(settle([&] {
        return fx.dialog->property("mode").toString() == QStringLiteral("save") &&
               findByObjectName(fx.dialogContent, QStringLiteral("saveTemplateNameField")) !=
                   nullptr;
    }));
    checkAccessibleClean(fx.window);

    // Verify IT-10 default choices: Ensemble, Score setup, Structure ON; Sound, Music OFF.
    QQuickItem* ensembleChip =
        findByObjectName(fx.dialogContent, QStringLiteral("includeEnsembleChip"));
    QQuickItem* setupChip =
        findByObjectName(fx.dialogContent, QStringLiteral("includeScoreSetupChip"));
    QQuickItem* structureChip =
        findByObjectName(fx.dialogContent, QStringLiteral("includeStructureChip"));
    QQuickItem* soundChip = findByObjectName(fx.dialogContent, QStringLiteral("includeSoundChip"));
    QQuickItem* musicChip = findByObjectName(fx.dialogContent, QStringLiteral("includeMusicChip"));
    REQUIRE(ensembleChip != nullptr);
    REQUIRE(setupChip != nullptr);
    REQUIRE(structureChip != nullptr);
    REQUIRE(soundChip != nullptr);
    REQUIRE(musicChip != nullptr);
    CHECK(ensembleChip->property("on").toBool());
    CHECK(setupChip->property("on").toBool());
    CHECK(structureChip->property("on").toBool());
    CHECK_FALSE(soundChip->property("on").toBool());
    CHECK_FALSE(musicChip->property("on").toBool());
    CHECK(
        hasVisibleLabelContaining(fx.dialogContent, QStringLiteral("Document identity excluded")));
    CHECK(hasVisibleLabelContaining(fx.dialogContent, QStringLiteral("Lead Guitar, Bass")));
    CHECK(hasVisibleLabelContaining(fx.dialogContent,
                                    QStringLiteral("Includes: Ensemble, Score setup, Structure")));
    CHECK_FALSE(
        hasVisibleLabelContaining(fx.dialogContent, QStringLiteral("Optional sound notices")));

    // Toggling Sound ON updates the live preview with missing optional sound notices.
    REQUIRE(QMetaObject::invokeMethod(soundChip, "clicked"));
    REQUIRE(settle([&] {
        return soundChip->property("on").toBool() &&
               hasVisibleLabelContaining(fx.dialogContent,
                                         QStringLiteral("Optional sound notices"));
    }));
    CHECK(hasVisibleLabelContaining(
        fx.dialogContent, QStringLiteral("Includes: Ensemble, Score setup, Structure, Sound")));

    // Enter name and description, then save template.
    QQuickItem* nameField =
        findByObjectName(fx.dialogContent, QStringLiteral("saveTemplateNameField"));
    QQuickItem* descField =
        findByObjectName(fx.dialogContent, QStringLiteral("saveTemplateDescriptionField"));
    // The button that saves is in the dialog's foot, where it shows in any
    // window.
    QQuickItem* saveBtn = findByObjectName(fx.dialogFooter, QStringLiteral("saveTemplateButton"));
    REQUIRE(nameField != nullptr);
    REQUIRE(descField != nullptr);
    REQUIRE(saveBtn != nullptr);
    CHECK(saveBtn->property("text").toString() == QStringLiteral("Save template"));
    nameField->setProperty("text", QStringLiteral("Live Studio Rig"));
    descField->setProperty("text", QStringLiteral("Saved from dialog"));
    REQUIRE(QMetaObject::invokeMethod(saveBtn, "clicked"));
    REQUIRE(settle([&] {
        return fx.dialog->property("mode").toString() == QStringLiteral("choose") &&
               fx.chooser.personalTemplates().size() == 1;
    }));
    const QString savedId = fx.chooser.lastSavedTemplateId();
    REQUIRE(!savedId.isEmpty());
    CHECK(fx.chooser.selectedTemplateId() == savedId);
    CHECK(hasVisibleLabelContaining(fx.dialogContent, QStringLiteral("Live Studio Rig")));
    CHECK(sourceSong.info().title == "My Studio Song");

    const std::filesystem::path savedPath =
        ghostnote::io::personalTemplateFilePath(dirPath, savedId.toUtf8().toStdString());
    const std::string savedDiskBytes = readText(savedPath);

    // 2. Saving with the same name requires destructive overwrite confirmation.
    REQUIRE(
        QMetaObject::invokeMethod(fx.dialog, "setMode", Q_ARG(QVariant, QStringLiteral("save"))));
    REQUIRE(
        settle([&] { return fx.dialog->property("mode").toString() == QStringLiteral("save"); }));
    nameField = findByObjectName(fx.dialogContent, QStringLiteral("saveTemplateNameField"));
    descField = findByObjectName(fx.dialogContent, QStringLiteral("saveTemplateDescriptionField"));
    saveBtn = findByObjectName(fx.dialogFooter, QStringLiteral("saveTemplateButton"));
    REQUIRE(nameField != nullptr);
    REQUIRE(descField != nullptr);
    REQUIRE(saveBtn != nullptr);
    nameField->setProperty("text", QStringLiteral("Live Studio Rig"));
    descField->setProperty("text", QStringLiteral("Overwritten description"));
    REQUIRE(QMetaObject::invokeMethod(saveBtn, "clicked"));
    REQUIRE(settle([&] { return fx.dialog->property("confirmingSaveOverwrite").toBool(); }));
    checkAccessibleClean(fx.window);

    // Cancel overwrite preserves existing description and disk bytes.
    QQuickItem* cancelOverwrite = findButton(fx.dialogContent, QStringLiteral("Cancel"));
    REQUIRE(cancelOverwrite != nullptr);
    REQUIRE(QMetaObject::invokeMethod(cancelOverwrite, "clicked"));
    REQUIRE(settle([&] { return !fx.dialog->property("confirmingSaveOverwrite").toBool(); }));
    CHECK(readText(savedPath) == savedDiskBytes);

    // Confirm overwrite updates the template.
    REQUIRE(QMetaObject::invokeMethod(saveBtn, "clicked"));
    REQUIRE(settle([&] { return fx.dialog->property("confirmingSaveOverwrite").toBool(); }));
    QQuickItem* confirmOverwrite = findButton(fx.dialogContent, QStringLiteral("Confirm replace"));
    REQUIRE(confirmOverwrite != nullptr);
    REQUIRE(QMetaObject::invokeMethod(confirmOverwrite, "clicked"));
    REQUIRE(settle([&] {
        return fx.dialog->property("mode").toString() == QStringLiteral("choose") &&
               fx.chooser.previewTemplate(savedId)
                       .value(QStringLiteral("description"))
                       .toString() == QStringLiteral("Overwritten description");
    }));
    const std::string updatedDiskBytes = readText(savedPath);

    // 3. Replace flow in Choose mode: prompt, failed atomic write preservation, then confirmed
    // replace.
    QQuickItem* replaceBtn = findButton(fx.dialogContent, QStringLiteral("Replace"));
    REQUIRE(replaceBtn != nullptr);
    REQUIRE(QMetaObject::invokeMethod(replaceBtn, "clicked"));
    REQUIRE(settle([&] { return fx.dialog->property("confirmingReplace").toBool(); }));
    checkAccessibleClean(fx.window);

    QQuickItem* replaceSoundChip =
        findByObjectName(fx.dialogContent, QStringLiteral("replaceSoundChip"));
    QQuickItem* replaceMusicChip =
        findByObjectName(fx.dialogContent, QStringLiteral("replaceMusicChip"));
    REQUIRE(replaceSoundChip != nullptr);
    REQUIRE(replaceMusicChip != nullptr);
    CHECK(replaceSoundChip->property("on").toBool());
    CHECK_FALSE(replaceMusicChip->property("on").toBool());
    REQUIRE(QMetaObject::invokeMethod(replaceMusicChip, "clicked"));
    REQUIRE(settle([&] { return replaceMusicChip->property("on").toBool(); }));

    fx.chooser.setAtomicWriterForTesting([](const std::filesystem::path&, std::string_view) {
        throw std::runtime_error("simulated replace write failure");
    });
    QQuickItem* confirmReplaceBtn = findButton(fx.dialogContent, QStringLiteral("Confirm replace"));
    REQUIRE(confirmReplaceBtn != nullptr);
    REQUIRE(QMetaObject::invokeMethod(confirmReplaceBtn, "clicked"));
    REQUIRE(settle([&] { return !fx.chooser.lastError().isEmpty(); }));
    CHECK(readText(savedPath) == updatedDiskBytes);
    CHECK(sourceSong.info().title == "My Studio Song");
    CHECK(fx.chooser.previewTemplate(savedId).value(QStringLiteral("description")).toString() ==
          QStringLiteral("Overwritten description"));

    // Restore writer and confirm replace succeeds.
    fx.chooser.setAtomicWriterForTesting({});
    REQUIRE(QMetaObject::invokeMethod(confirmReplaceBtn, "clicked"));
    REQUIRE(settle([&] {
        return !fx.dialog->property("confirmingReplace").toBool() &&
               fx.chooser.previewTemplate(savedId)
                   .value(QStringLiteral("included"))
                   .toMap()
                   .value(QStringLiteral("music"))
                   .toBool();
    }));

    INFO(heardWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(heardWarnings().isEmpty());
}
