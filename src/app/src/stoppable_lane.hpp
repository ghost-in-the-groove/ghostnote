// SPDX-License-Identifier: AGPL-3.0-or-later
// A lane whose jobs are told when no one wants their result any more.
#pragma once

#include "job_lane.hpp"

#include <atomic>
#include <functional>
#include <memory>
#include <utility>

namespace ghostnote::app {

/// A JobLane of jobs that can stop halfway, such as reading an instrument's
/// samples: a newer request, drop() and the lane's end raise the flag of the
/// job before, which returns what it likes, delivered to no one.
template <typename Result>
class StoppableLane {
public:
    using Stop = std::shared_ptr<const std::atomic<bool>>;
    using Lane = JobLane<Result>;

    explicit StoppableLane(QObject* context, std::function<void()> busyChanged = {})
        : lane_(context, std::move(busyChanged)) {}
    ~StoppableLane() { raise(); }
    StoppableLane(const StoppableLane&) = delete;
    StoppableLane& operator=(const StoppableLane&) = delete;
    StoppableLane(StoppableLane&&) = delete;
    StoppableLane& operator=(StoppableLane&&) = delete;

    /// JobLane::request(), the job given its flag.
    void request(std::function<Result(const Stop&)> job, typename Lane::Done done,
                 typename Lane::Failed failed = {}) {
        raise();
        stop_ = std::make_shared<std::atomic<bool>>(false);
        lane_.request([job = std::move(job), stop = Stop(stop_)] { return job(stop); },
                      std::move(done), std::move(failed));
    }

    void drop() {
        raise();
        lane_.drop();
    }

    [[nodiscard]] bool busy() const noexcept { return lane_.busy(); }

private:
    void raise() noexcept {
        if (stop_) {
            stop_->store(true);
        }
    }

    Lane lane_;
    std::shared_ptr<std::atomic<bool>> stop_;
};

} // namespace ghostnote::app
