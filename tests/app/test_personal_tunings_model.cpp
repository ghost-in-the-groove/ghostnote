// SPDX-License-Identifier: AGPL-3.0-or-later
#include "personal_tunings_model.hpp"
#include <QDir>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>

namespace {

using ghostnote::app::PersonalTuningsModel;

struct TempDirGuard {
    std::filesystem::path dir;
    explicit TempDirGuard(const std::filesystem::path& path) : dir(path) {
        std::filesystem::create_directories(dir);
    }
    ~TempDirGuard() {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

bool containsPresetName(const QVariantList& list, const QString& name) {
    for (const QVariant& item : list) {
        if (item.toMap().value(QStringLiteral("name")).toString() == name) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("PersonalTuningsModel persists across restarts and exposes personal tunings to Add track",
          "[personal_tuning][app]") {
    const TempDirGuard guard(std::filesystem::temp_directory_path() / "ghostnote_it09_app_test");
    const QString path = QString::fromStdU16String((guard.dir / "tunings.json").u16string());

    {
        PersonalTuningsModel model;
        model.setStoragePath(path);
        model.setRemember(true);

        // Saving with a capo > 0 keeps open strings intact and reports it.
        REQUIRE(model.saveTuning(QStringLiteral("Folk Open G"), QStringLiteral("guitars"),
                                 QStringLiteral("D2 G2 D3 G3 B3 D4"),
                                 QStringLiteral("lowest-to-highest"), false, 3));
        REQUIRE(model.lastError().isEmpty());
        REQUIRE(model.lastMessage().contains(QStringLiteral("capo"), Qt::CaseInsensitive));

        // Duplicate name without confirmReplace fails cleanly with pendingReplaceId.
        REQUIRE(!model.saveTuning(QStringLiteral("Folk Open G"), QStringLiteral("guitars"),
                                  QStringLiteral("C2 G2 C3 G3 C4 E4")));
        REQUIRE(!model.pendingReplaceId().isEmpty());

        // Built-in presets cannot be deleted directly, only duplicated.
        REQUIRE(!model.removePreset(QStringLiteral("guitar")));
        REQUIRE(!model.lastError().isEmpty());
        REQUIRE(model.duplicatePreset(QStringLiteral("bass-drop-d"),
                                      QStringLiteral("Studio Drop D Bass")));
    }

    // Fresh instance simulates app restart: saved presets appear immediately and in Add track.
    PersonalTuningsModel restarted;
    restarted.setStoragePath(path);
    restarted.setRemember(true);

    REQUIRE(restarted.personalPresets().size() == 2);
    REQUIRE(containsPresetName(restarted.presetsForAddTrack(QStringLiteral("electric-guitar")),
                               QStringLiteral("Folk Open G")));
    REQUIRE(containsPresetName(restarted.presetsForAddTrack(QStringLiteral("electric-bass")),
                               QStringLiteral("Studio Drop D Bass")));
    // Guitar list should not include bass personal tunings and piano has none.
    REQUIRE(!containsPresetName(restarted.presetsForAddTrack(QStringLiteral("electric-guitar")),
                                QStringLiteral("Studio Drop D Bass")));
    REQUIRE(restarted.presetsForAddTrack(QStringLiteral("acoustic-piano")).isEmpty());

    const QString folkId =
        restarted.personalPresets().first().toMap().value(QStringLiteral("id")).toString();
    REQUIRE(restarted.renamePreset(folkId, QStringLiteral("Stage Open G")));
    REQUIRE(containsPresetName(restarted.personalPresets(), QStringLiteral("Stage Open G")));
    REQUIRE(restarted.removePreset(folkId));
    REQUIRE(!containsPresetName(restarted.personalPresets(), QStringLiteral("Stage Open G")));
}
