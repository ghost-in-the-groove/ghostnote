// SPDX-License-Identifier: AGPL-3.0-or-later
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFuture>
#include <QObject>
#include <QPromise>
#include <QtConcurrentRun>
#include <catch2/catch_test_macros.hpp>
#include <when_done.hpp>

#include <exception>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>

using ghostnote::app::whenDone;

namespace {

// A failure handler for jobs expected to succeed.
const auto unexpectedFailure = [](const std::exception_ptr&) {
    FAIL("the job failed");
};

std::string messageOf(const std::exception_ptr& failure) {
    try {
        std::rethrow_exception(failure);
    } catch (const std::exception& error) {
        return error.what();
    } catch (...) {
        return "(not a std::exception)";
    }
}

// Processes events until `done` holds or a second has gone by.
template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 15000) {
        QCoreApplication::processEvents();
    }
    return done();
}

} // namespace

TEST_CASE("whenDone hands over a job that has already finished from the event loop",
          "[app][jobs]") {
    QObject context;
    int got = 0;
    whenDone(
        QtFuture::makeReadyValueFuture(42), &context, [&got](int value) { got = value; },
        unexpectedFailure);
    // Not inside the call that started the job, where a later edit of the
    // same call may already have replaced its result.
    CHECK(got == 0);
    CHECK(settle([&got] { return got == 42; }));
}

TEST_CASE("whenDone hands over a job that finishes later from the event loop", "[app][jobs]") {
    QObject context;
    QPromise<int> promise;
    promise.start();
    int got = 0;
    whenDone(promise.future(), &context, [&got](int value) { got = value; }, unexpectedFailure);
    promise.addResult(7);
    promise.finish();
    // Finished on this very thread: still not at once.
    CHECK(got == 0);
    CHECK(settle([&got] { return got == 7; }));
}

TEST_CASE("whenDone hands nothing to a context that has gone", "[app][jobs]") {
    int got = 0;
    {
        auto context = std::make_unique<QObject>();
        whenDone(
            QtFuture::makeReadyValueFuture(5), context.get(), [&got](int value) { got = value; },
            unexpectedFailure);
        // The result waits in the event queue; its context goes first.
    }
    for (int i = 0; i < 10; ++i) {
        QCoreApplication::processEvents();
    }
    CHECK(got == 0);
}

TEST_CASE("whenDone hands a job that threw to its failure handler, from the event loop",
          "[app][jobs]") {
    QObject context;
    bool done = false;
    std::string failure;
    whenDone(
        QtFuture::makeExceptionalFuture<int>(std::make_exception_ptr(std::runtime_error("broke"))),
        &context, [&done](int) { done = true; },
        [&failure](const std::exception_ptr& error) { failure = messageOf(error); });
    CHECK(failure.empty());
    CHECK(settle([&failure] { return !failure.empty(); }));
    CHECK(failure == "broke");
    CHECK_FALSE(done);
}

TEST_CASE("whenDone hands a job that threw something else to its failure handler", "[app][jobs]") {
    QObject context;
    std::string failure;
    whenDone(
        QtFuture::makeExceptionalFuture<int>(std::make_exception_ptr(3)), &context, [](int) {},
        [&failure](const std::exception_ptr& error) { failure = messageOf(error); });
    CHECK(settle([&failure] { return !failure.empty(); }));
    CHECK(failure == "(not a std::exception)");
}

TEST_CASE("whenDone hands a job that ended with no result to its failure handler", "[app][jobs]") {
    QObject context;
    QPromise<int> promise;
    promise.start();
    bool failed = false;
    whenDone(
        promise.future(), &context, [](int) {},
        [&failed](const std::exception_ptr& error) { failed = error != nullptr; });
    promise.future().cancel();
    promise.finish();
    CHECK(settle([&failed] { return failed; }));
}

TEST_CASE("whenDone hands no failure to a context that has gone", "[app][jobs]") {
    bool failed = false;
    {
        auto context = std::make_unique<QObject>();
        whenDone(
            QtFuture::makeExceptionalFuture<int>(std::make_exception_ptr(std::runtime_error("x"))),
            context.get(), [](int) {}, [&failed](const std::exception_ptr&) { failed = true; });
    }
    for (int i = 0; i < 10; ++i) {
        QCoreApplication::processEvents();
    }
    CHECK_FALSE(failed);
}

TEST_CASE("whenDone hands the exception a worker job threw, not Qt's wrapping of it",
          "[app][jobs]") {
    QObject context;
    std::string failure;
    // Through std::function: a lambda that only throws makes Qt's code after
    // the call unreachable, which MSVC warns about when optimising.
    const std::function<int()> job = []() -> int {
        throw std::runtime_error("the worker's own");
    };
    whenDone(
        QtConcurrent::run(job), &context, [](int) {},
        [&failure](const std::exception_ptr& error) { failure = messageOf(error); });
    CHECK(settle([&failure] { return !failure.empty(); }));
    CHECK(failure == "the worker's own");
    for (int i = 0; i < 10; ++i) {
        QCoreApplication::processEvents();
    }
    CHECK(failure == "the worker's own"); // and nothing after it
}
