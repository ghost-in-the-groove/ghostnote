// SPDX-License-Identifier: AGPL-3.0-or-later
// Results of worker jobs, handed to the interface thread from its event loop
// (ADR-0054), and their failures (ADR-0295).
#pragma once

#include <QException>
#include <QFuture>
#include <QMetaObject>
#include <QObject>

#include <exception>
#include <memory>
#include <utility>

namespace ghostnote::app {

/// What a worker job that ended with neither a result nor an exception
/// throws to its failure handler: one cancelled, or dropped from its pool.
struct JobCancelled {};

/// Calls `done` with the result of `job`, or `failed` with the exception it
/// threw, on `context`'s thread, always from its event loop and never inside
/// this call, or not at all once `context` is gone. One of the two runs, once:
/// whoever waits for the job, a counter, a busy flag, a queue, settles either
/// way (ADR-0295). A job cancelled before it gave a result fails with
/// JobCancelled.
///
/// `QFuture::then(context, ...)` alone runs the continuation at once when the
/// job has already finished as it is attached, inside the call that started
/// it. Then an edit shows its layout although the next edit of the same call
/// has already replaced it, and how many layouts a call shows depends on how
/// fast the workers are. A continuation taking the result alone is skipped
/// when the job throws, which leaves its caller waiting for ever.
template <typename T, typename Done, typename Failed>
void whenDone(QFuture<T> job, QObject* context, Done done, Failed failed) {
    struct Handlers {
        Done done;
        Failed failed;
        bool settled = false; // on context's thread
    };
    auto handlers = std::make_shared<Handlers>(Handlers{std::move(done), std::move(failed), false});
    const auto fail = [context, handlers](std::exception_ptr failure) {
        handlers->settled = true;
        QMetaObject::invokeMethod(
            context, [handlers, failure] { handlers->failed(failure); }, Qt::QueuedConnection);
    };
    std::move(job)
        .then(context,
              [context, handlers, fail](QFuture<T> finished) {
                  std::exception_ptr failure;
                  try {
                      handlers->settled = true;
                      QMetaObject::invokeMethod(
                          context,
                          [handlers, result = finished.result()] { handlers->done(result); },
                          Qt::QueuedConnection);
                  } catch (const QUnhandledException& unhandled) {
                      // What QtConcurrent::run wraps a job's own exception in.
                      failure =
                          unhandled.exception() ? unhandled.exception() : std::current_exception();
                  } catch (...) {
                      failure = std::current_exception();
                  }
                  if (failure) {
                      fail(failure);
                  }
              })
        // Qt counts a job that threw as cancelled too, so this runs after the
        // continuation above for it: only a job with neither result nor
        // exception is failed here.
        .onCanceled(context, [handlers, fail] {
            if (!handlers->settled) {
                fail(std::make_exception_ptr(JobCancelled{}));
            }
        });
}

} // namespace ghostnote::app
