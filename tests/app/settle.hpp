// SPDX-License-Identifier: AGPL-3.0-or-later
// Waiting for what the app does in the background, in the tests that have no
// event loop running.
#pragma once

#include <QCoreApplication>
#include <QElapsedTimer>

namespace ghostnote::app::testing {

/// Handles events until `done` holds, and says whether it did in time. The
/// default is for a machine busy with other tests: only a failure waits it out.
template <typename Done>
bool settle(Done done, int timeoutMs = 30000) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < timeoutMs) {
        QCoreApplication::processEvents();
    }
    return done();
}

} // namespace ghostnote::app::testing
