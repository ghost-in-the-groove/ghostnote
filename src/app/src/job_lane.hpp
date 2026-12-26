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
/// `interim` requests are the steps of a drag, which never ends to ask (ADR-0504):
/// what one gives is delivered too when only another of them waits, so that each
/// step that gets done shows, and not the last alone.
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
    void request(Job job, Done done, Failed failed = {}, bool interim = false) {
        ++work_.asked;
        Request request{.generation = ++generation_,
                        .job = std::move(job),
                        .done = std::move(done),
                        .failed = std::move(failed),
                        .interim = interim};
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
        dropped_ = ++generation_;
        if (waiting_) {
            ++work_.skipped;
            waiting_.reset();
        }
    }

    /// Whether a job runs.
    [[nodiscard]] bool busy() const noexcept { return running_; }
    [[nodiscard]] const LaneWork& work() const noexcept { return work_; }

private:
    struct Request {
        std::uint64_t generation;
        Job job;
        Done done;
        Failed failed;
        bool interim;
    };

    void start(Request request) {
        running_ = true;
        ++work_.run;
        // The job's value or its exception, never both: one settling.
        auto settle = [this, generation = request.generation, interim = request.interim,
                       done = std::move(request.done),
                       failed = std::move(request.failed)](const Result* value,
                                                           const std::exception_ptr& failure) {
            running_ = false;
            if (waiting_) { // a newer request: run it instead
                const bool shows =
                    interim && waiting_->interim && generation > dropped_ && value != nullptr;
                Request next = std::move(*waiting_);
                waiting_.reset();
                start(std::move(next));
                if (shows) {
                    done(*value);
                } else {
                    ++work_.stale;
                }
                return;
            }
            notify();
            if (generation != generation_) {
                ++work_.stale;
                return;
            }
            if (value != nullptr) {
                done(*value); // which may ask again
            } else if (failed) {
                failed(failure);
            }
        };
        whenDone(
            QtConcurrent::run(pool_, std::move(request.job)), context_,
            [settle](const Result& value) { settle(&value, nullptr); },
            [settle](const std::exception_ptr& failure) { settle(nullptr, failure); });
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
    std::uint64_t dropped_ = 0;    ///< what drop() last left behind
    LaneWork work_;
};

} // namespace ghostnote::app
