// SPDX-License-Identifier: AGPL-3.0-or-later
// A flow of worker jobs whose results matter only while they are the newest
// asked for (ADR-0110).
#pragma once

#include "when_done.hpp"
#include <QObject>
#include <QThreadPool>
#include <QtConcurrentRun>

#include <cstdint>
#include <exception>
#include <expected>
#include <functional>
#include <optional>
#include <utility>

namespace ghostnote::app {

/// What a lane did since it was made.
struct LaneWork {
    std::uint64_t asked = 0;   ///< requests made
    std::uint64_t run = 0;     ///< jobs started
    std::uint64_t skipped = 0; ///< requests a newer one, or drop(), replaced before they ran
    std::uint64_t stale = 0;   ///< jobs run whose result was not delivered

    friend bool operator==(const LaneWork&, const LaneWork&) = default;
};

/// A flow of jobs run on worker threads, such as laying the score out, whose
/// results matter only while they are the newest asked for.
///
/// At most one job runs. A request made meanwhile waits, replacing the one
/// already waiting, and its job starts once the running one ends. A job's
/// result reaches its `done` on `context`'s thread, from its event loop, only
/// if no request came after it and drop() was not called since. So a burst of
/// requests runs two jobs, the first and the last, however long the burst,
/// and a result older than one already delivered is never delivered.
///
/// A job cannot be stopped once it runs: drop() only stops waiting for it.
/// The lane must not outlive `context`.
template <typename Result>
class JobLane {
public:
    using Job = std::function<Result()>;
    using Done = std::function<void(const Result&)>;
    using Failed = std::function<void(std::exception_ptr)>;

    /// `busyChanged`, when given, is called each time busy() changes.
    explicit JobLane(QObject* context, std::function<void()> busyChanged = {},
                     QThreadPool* pool = QThreadPool::globalInstance())
        : context_(context), busyChanged_(std::move(busyChanged)), pool_(pool) {}

    /// Asks for `job`, run at once when no job runs, else once the running one
    /// ends. On the context's event loop, the newest request gets either
    /// `done` with its result or `failed`, if supplied, with its exception.
    void request(Job job, Done done, Failed failed = {}) {
        ++work_.asked;
        Request request{.generation = ++generation_,
                        .job = std::move(job),
                        .done = std::move(done),
                        .failed = std::move(failed)};
        if (running_) {
            if (waiting_) {
                ++work_.skipped;
            }
            waiting_.emplace(std::move(request));
            return;
        }
        start(std::move(request));
        notify();
    }

    /// Delivers nothing of what runs or waits now: the song they were for is
    /// gone.
    void drop() {
        ++generation_;
        if (waiting_) {
            ++work_.skipped;
            waiting_.reset();
        }
    }

    /// Whether a job runs.
    [[nodiscard]] bool busy() const noexcept { return running_; }
    [[nodiscard]] const LaneWork& work() const noexcept { return work_; }

private:
    using Outcome = std::expected<Result, std::exception_ptr>;

    struct Request {
        std::uint64_t generation;
        Job job;
        Done done;
        Failed failed;
    };

    void start(Request request) {
        running_ = true;
        ++work_.run;
        whenDone(QtConcurrent::run(pool_,
                                   [job = std::move(request.job)]() -> Outcome {
                                       try {
                                           return job();
                                       } catch (...) {
                                           return std::unexpected(std::current_exception());
                                       }
                                   }),
                 context_,
                 [this, generation = request.generation, done = std::move(request.done),
                  failed = std::move(request.failed)](const Outcome& outcome) {
                     running_ = false;
                     if (waiting_) {
                         ++work_.stale; // a newer request waits: run it instead
                         Request next = std::move(*waiting_);
                         waiting_.reset();
                         start(std::move(next));
                         return;
                     }
                     notify();
                     if (generation != generation_) {
                         ++work_.stale;
                         return;
                     }
                     if (outcome) {
                         done(*outcome); // which may ask again
                     } else if (failed) {
                         failed(outcome.error());
                     }
                 });
    }

    void notify() const {
        if (busyChanged_) {
            busyChanged_();
        }
    }

    QObject* context_;
    std::function<void()> busyChanged_;
    QThreadPool* pool_;
    std::optional<Request> waiting_;
    bool running_ = false;
    std::uint64_t generation_ = 0; ///< advanced by request() and drop()
    LaneWork work_;
};

} // namespace ghostnote::app
