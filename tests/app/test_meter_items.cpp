// SPDX-License-Identifier: AGPL-3.0-or-later
// A meter's item that only asks for its point, or only gives its numbers,
// draws nothing: it must not ask Qt to paint it, which warns.
#include "compressor_items.hpp"
#include "limiter_items.hpp"
#include <QColor>
#include <QString>
#include <QStringList>
#include <QtLogging>
#include <catch2/catch_test_macros.hpp>

namespace {

QStringList& heard() {
    static QStringList messages;
    return messages;
}

void keep(QtMsgType /*type*/, const QMessageLogContext& /*context*/, const QString& message) {
    heard().append(message);
}

void changeAll(ghostnote::app::MeterItem& item) {
    item.setTrack(QColor(Qt::black));
    item.setColour(QColor(Qt::white));
    item.setHot(QColor(Qt::yellow));
    item.setSize({40.0, 8.0});
    item.setActive(false);
    item.setActive(true);
}

} // namespace

TEST_CASE("app.meter items: a meter with nothing to draw asks for no painting", "[app][meters]") {
    heard().clear();
    const QtMessageHandler previous = qInstallMessageHandler(keep);
    {
        ghostnote::app::MeterAskItem ask;
        changeAll(ask);
        ghostnote::app::MeterNumbersItem numbers;
        changeAll(numbers);
    }
    qInstallMessageHandler(previous);
    CHECK(heard().filter(QStringLiteral("without content")).isEmpty());
}
