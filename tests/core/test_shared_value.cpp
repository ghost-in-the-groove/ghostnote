// SPDX-License-Identifier: AGPL-3.0-or-later
// Copy-on-write and thread synchronization for SharedValue<T> (ADR-0051).
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/shared_value.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <optional>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using ghostnote::core::Beat;
using ghostnote::core::Duration;
using ghostnote::core::Measure;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::SharedValue;

Beat makeBeat(int key) {
    return Beat{.duration = Duration(NoteValue::Quarter),
                .notes = {Note{.pitch = Pitch::fromMidi(key)}}};
}

} // namespace

TEST_CASE("SharedValue is a pointer-sized handle that copies only when shared",
          "[core][shared_value]") {
    static_assert(sizeof(SharedValue<Measure>) == sizeof(void*));
    static_assert(SharedValue<Measure>::controlBlockBytes() >= sizeof(std::atomic<std::size_t>));
    static_assert(std::is_nothrow_copy_constructible_v<SharedValue<Measure>>);
    static_assert(std::is_nothrow_copy_assignable_v<SharedValue<Measure>>);
    static_assert(std::is_nothrow_move_constructible_v<SharedValue<Measure>>);
    static_assert(std::is_nothrow_move_assignable_v<SharedValue<Measure>>);

    SharedValue<Measure> a;
    a.edit().voices[0].beats.push_back(makeBeat(60));
    const Measure* initialAddress = &a.get();

    // Unshared edit mutates in place.
    a.edit().voices[0].beats.push_back(makeBeat(62));
    CHECK(&a.get() == initialAddress);
    CHECK(a.get().voices[0].beats.size() == 2);

    // Copies share the same Block until one edits.
    SharedValue<Measure> b = a;
    CHECK(a.shares(b));
    CHECK(&a.get() == &b.get());
    CHECK(a == b);

    b.edit().voices[0].beats.push_back(makeBeat(64));
    CHECK_FALSE(a.shares(b));
    CHECK(a != b);
    CHECK(a.get().voices[0].beats.size() == 2);
    CHECK(b.get().voices[0].beats.size() == 3);

    // Self-copy and self-move keep the instance intact; moved-from copies stay safe.
    auto* aSelf = &a;
    a = *aSelf;
    CHECK(a.get().voices[0].beats.size() == 2);

    SharedValue<Measure> c(std::move(a));
    SharedValue<Measure> movedFromCopy(a);
    CHECK_FALSE(c.shares(movedFromCopy));
    CHECK(c.get().voices[0].beats.size() == 2);

    b = movedFromCopy;
    CHECK(b.shares(movedFromCopy));
    b = c;
    CHECK(b.shares(c));
    CHECK(b.get().voices[0].beats.size() == 2);
}

TEST_CASE("SharedValue copies and edits stay race-free across concurrent readers and writers",
          "[core][shared_value]") {
    constexpr int kRounds = 400;
    constexpr int kWorkers = 6;

    Measure seedMeasure;
    seedMeasure.voices[0].beats.push_back(makeBeat(57));
    seedMeasure.voices[0].beats.push_back(makeBeat(59));

    {
        std::vector<SharedValue<Measure>> slots;
        std::vector<std::optional<SharedValue<Measure>>> results(
            static_cast<std::size_t>(kWorkers));
        std::vector<int> readOk(static_cast<std::size_t>(kWorkers), 0);
        std::atomic<int> roundGate{0};
        std::atomic<int> picked{0};
        std::atomic<int> finished{0};

        std::vector<std::thread> workers;
        workers.reserve(kWorkers);
        for (int w = 0; w < kWorkers; ++w) {
            workers.emplace_back([&, w] {
                for (int round = 1; round <= kRounds; ++round) {
                    while (roundGate.load(std::memory_order_acquire) < round) {
                        std::this_thread::yield();
                    }
                    SharedValue<Measure> local = std::move(slots[static_cast<std::size_t>(w)]);
                    picked.fetch_add(1, std::memory_order_acq_rel);
                    while (picked.load(std::memory_order_acquire) < kWorkers) {
                        std::this_thread::yield();
                    }
                    if (w % 2 == 0) {
                        const Measure& m = local.get();
                        const bool ok =
                            m.voices[0].beats.size() == 2 &&
                            m.voices[0].beats[0].notes.front().pitch.midiNumber() == 57 &&
                            m.voices[0].beats[1].notes.front().pitch.midiNumber() == 59;
                        readOk[static_cast<std::size_t>(w)] = ok ? 1 : 0;
                        local = SharedValue<Measure>{};
                    } else {
                        Measure& edited = local.edit();
                        if (edited.voices[0].beats.size() == 2) {
                            edited.voices[0].beats.push_back(makeBeat(60 + w));
                        }
                        results[static_cast<std::size_t>(w)].emplace(std::move(local));
                    }
                    finished.fetch_add(1, std::memory_order_release);
                }
            });
        }

        for (int round = 1; round <= kRounds; ++round) {
            {
                const SharedValue<Measure> seed(seedMeasure);
                slots.assign(static_cast<std::size_t>(kWorkers), seed);
            }
            std::ranges::fill(readOk, 0);
            for (auto& out : results) {
                out.reset();
            }
            picked.store(0, std::memory_order_relaxed);
            finished.store(0, std::memory_order_relaxed);
            roundGate.store(round, std::memory_order_release);

            while (finished.load(std::memory_order_acquire) < kWorkers) {
                std::this_thread::yield();
            }
            for (int w = 0; w < kWorkers; ++w) {
                if (w % 2 == 0) {
                    CHECK(readOk[static_cast<std::size_t>(w)] == 1);
                } else {
                    const auto& out = results[static_cast<std::size_t>(w)];
                    REQUIRE(out.has_value());
                    REQUIRE(out->get().voices[0].beats.size() == 3);
                    CHECK(out->get().voices[0].beats[2].notes.front().pitch.midiNumber() == 60 + w);
                }
            }
        }
        for (std::thread& worker : workers) {
            worker.join();
        }
    }

    // Stress the 2-thread handoff where thread A reads and drops the sole other
    // reference just before thread B sees refs == 1 and edits in place.
    {
        SharedValue<Measure> shared;
        SharedValue<Measure> copy;
        std::atomic<int> roundGate{0};
        std::atomic<int> ready{0};
        std::atomic<int> finished{0};
        bool readOk = false;

        std::thread dropper([&] {
            for (int round = 1; round <= kRounds; ++round) {
                while (roundGate.load(std::memory_order_acquire) < round) {
                    std::this_thread::yield();
                }
                ready.fetch_add(1, std::memory_order_acq_rel);
                while (ready.load(std::memory_order_acquire) < 2) {
                    std::this_thread::yield();
                }
                readOk = copy.get().voices[0].beats.size() == 2 &&
                         copy.get().voices[0].beats[1].notes.front().pitch.midiNumber() == 59;
                copy = SharedValue<Measure>{};
                finished.fetch_add(1, std::memory_order_release);
            }
        });
        std::thread editor([&] {
            for (int round = 1; round <= kRounds; ++round) {
                while (roundGate.load(std::memory_order_acquire) < round) {
                    std::this_thread::yield();
                }
                ready.fetch_add(1, std::memory_order_acq_rel);
                while (ready.load(std::memory_order_acquire) < 2) {
                    std::this_thread::yield();
                }
                shared.edit().voices[0].beats.push_back(makeBeat(64));
                finished.fetch_add(1, std::memory_order_release);
            }
        });

        for (int round = 1; round <= kRounds; ++round) {
            shared = SharedValue<Measure>(seedMeasure);
            copy = shared;
            readOk = false;
            ready.store(0, std::memory_order_relaxed);
            finished.store(0, std::memory_order_relaxed);
            roundGate.store(round, std::memory_order_release);

            while (finished.load(std::memory_order_acquire) < 2) {
                std::this_thread::yield();
            }
            CHECK(readOk);
            REQUIRE(shared.get().voices[0].beats.size() == 3);
            CHECK(shared.get().voices[0].beats[2].notes.front().pitch.midiNumber() == 64);
        }
        dropper.join();
        editor.join();
    }
}
