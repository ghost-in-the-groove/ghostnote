// SPDX-License-Identifier: AGPL-3.0-or-later
// The slot handover between one writer and the audio thread (ADR-0403), which
// RecordingStream's ring slots and RecordingPlayback's sync maps go through.
#include <ghostnote/audio/slot_handover.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <utility>
#include <vector>

#if defined(__has_feature)
#if __has_feature(realtime_sanitizer)
#define GHOSTNOTE_HAS_RTSAN 1
#else
#define GHOSTNOTE_HAS_RTSAN 0
#endif
#else
#define GHOSTNOTE_HAS_RTSAN 0
#endif

#if GHOSTNOTE_HAS_RTSAN
#define GHOSTNOTE_NONBLOCKING [[clang::nonblocking]]
#else
#define GHOSTNOTE_NONBLOCKING
#endif

namespace {

using ghostnote::audio::detail::SlotHandover;

// Every word tells the generation the slot was filled for, so a reader sees
// at once a slot refilled under it.
struct Stamp {
    std::array<std::uint64_t, 8> words{};
};

bool stampedWith(const Stamp& stamp, std::uint64_t generation) {
    return std::ranges::all_of(stamp.words,
                               [generation](std::uint64_t word) { return word == generation; });
}

template <typename Handover>
void publishNext(Handover& handover) {
    const std::size_t index = handover.freeSlot();
    const std::uint64_t generation = handover.generation() + 1;
    handover.slot(index).words.fill(generation);
    handover.publish(index, generation);
}

struct PublishBeforeConfirm;
using SeamedHandover = SlotHandover<Stamp, PublishBeforeConfirm>;

// The writer publishing between the reader's pin and its confirmation, so
// that the confirmation fails, `publishes` times.
struct PublishBeforeConfirm {
    static inline SeamedHandover* handover = nullptr;
    static inline int publishes = 0;

    static void beforeConfirm() noexcept {
        if (handover != nullptr && publishes > 0) {
            --publishes;
            publishNext(*handover);
        }
    }
};

// Sets the seam for one test and clears it however the test ends.
class SeamScope {
public:
    SeamScope(SeamedHandover& handover, int publishes) noexcept {
        PublishBeforeConfirm::handover = &handover;
        PublishBeforeConfirm::publishes = publishes;
    }
    ~SeamScope() {
        PublishBeforeConfirm::handover = nullptr;
        PublishBeforeConfirm::publishes = 0;
    }
    SeamScope(const SeamScope&) = delete;
    SeamScope& operator=(const SeamScope&) = delete;
    SeamScope(SeamScope&&) = delete;
    SeamScope& operator=(SeamScope&&) = delete;
};

// A payload that owns memory, as a sync map does.
struct Table {
    std::vector<double> values;
};

// The audio thread's side: pin, read, let go.
double sumRealtime(const SlotHandover<Table>& handover,
                   std::uint64_t& generation) noexcept GHOSTNOTE_NONBLOCKING {
    const SlotHandover<Table>::ConstPin pin = handover.pin();
    generation = pin.generation();
    double sum = 0.0;
    if (pin) {
        for (const double value : pin->values) {
            sum += value;
        }
    }
    return sum;
}

struct Reads {
    std::uint64_t confirmed = 0;
    std::uint64_t unconfirmed = 0;
    std::uint64_t torn = 0;      // a value of another generation, or a wrong size
    std::uint64_t backwards = 0; // a generation older than one read before
    std::uint64_t lastGeneration = 0;
};

void readRealtime(const SlotHandover<Table>& handover, std::size_t size,
                  Reads& reads) noexcept GHOSTNOTE_NONBLOCKING {
    const SlotHandover<Table>::ConstPin pin = handover.pin();
    if (!pin) {
        ++reads.unconfirmed;
        return;
    }
    ++reads.confirmed;
    const auto expected = static_cast<double>(pin.generation());
    bool torn = pin->values.size() != size;
    for (const double value : pin->values) {
        torn = torn || value != expected;
    }
    reads.torn += torn ? 1U : 0U;
    reads.backwards += pin.generation() < reads.lastGeneration ? 1U : 0U;
    reads.lastGeneration = pin.generation();
}

} // namespace

TEST_CASE("SlotHandover: nothing is pinned before the first publish", "[audio][slot_handover]") {
    SlotHandover<Stamp> handover;
    CHECK(handover.generation() == 0);
    CHECK(handover.latest() == nullptr);
    {
        const SlotHandover<Stamp>::Pin pin = handover.pin();
        CHECK_FALSE(pin);
        CHECK(pin.generation() == 0);
    }

    publishNext(handover);
    CHECK(handover.generation() == 1);
    REQUIRE(handover.latest() != nullptr);
    CHECK(stampedWith(*handover.latest(), 1));
    const SlotHandover<Stamp>::ConstPin pin = std::as_const(handover).pin();
    REQUIRE(pin);
    CHECK(pin.generation() == 1);
    CHECK(&*pin == handover.latest());
}

TEST_CASE("SlotHandover: a pin no confirmation holds gives the reader nothing the writer may "
          "refill",
          "[audio][slot_handover]") {
    // The writer publishes between every pin and its confirmation, as often as
    // the reader tries. Reading the slot seen last, never pinned, would let
    // the writer's second publish after that refill it under the reader.
    SeamedHandover handover;
    publishNext(handover);
    SeamScope seam(handover, SeamedHandover::kPinAttempts);
    const SeamedHandover::ConstPin pin = std::as_const(handover).pin();
    REQUIRE(handover.generation() == 1U + static_cast<std::uint64_t>(SeamedHandover::kPinAttempts));

    for (int publish = 0; publish < 6; ++publish) {
        if (pin) {
            CHECK(&handover.slot(handover.freeSlot()) != &*pin);
        }
        publishNext(handover);
        if (pin) {
            CHECK(stampedWith(*pin, pin.generation()));
        }
    }
    CHECK_FALSE(pin);
    CHECK(pin.generation() == 0);
}

TEST_CASE("SlotHandover: a confirmed pin keeps its slot through every later publish",
          "[audio][slot_handover]") {
    SeamedHandover handover;
    publishNext(handover);
    SeamScope seam(handover, SeamedHandover::kPinAttempts - 1);
    const Stamp* held = nullptr;
    {
        const SeamedHandover::Pin pin = handover.pin();
        REQUIRE(pin);
        // The last attempt confirmed the slot the writer published last.
        CHECK(pin.generation() == handover.generation());
        CHECK(&*pin == handover.latest());
        held = &*pin;
        for (int publish = 0; publish < 9; ++publish) {
            CHECK(&handover.slot(handover.freeSlot()) != held);
            publishNext(handover);
        }
        CHECK(stampedWith(*pin, pin.generation()));
    }
    // Let go, the slot is the writer's again.
    CHECK(handover.latest() != held);
    CHECK(&handover.slot(handover.freeSlot()) == held);
}

TEST_CASE("SlotHandover realtime: pinning, reading and letting go allocate and lock nothing",
          "[audio][realtime][slot_handover]") {
    SlotHandover<Table> handover;
    std::uint64_t generation = 99;
    CHECK(sumRealtime(handover, generation) == 0.0);
    CHECK(generation == 0);
    for (std::uint64_t next = 1; next <= 4; ++next) {
        const std::size_t index = handover.freeSlot();
        handover.slot(index).values.assign(16, static_cast<double>(next));
        handover.publish(index, next);
        CHECK(sumRealtime(handover, generation) == 16.0 * static_cast<double>(next));
        CHECK(generation == next);
    }
}

TEST_CASE("SlotHandover realtime: a publishing thread never refills the slot a reading thread "
          "holds",
          "[audio][realtime][slot_handover]") {
    // The writer moves a new table into a free slot and frees the old one, as
    // RecordingPlayback::setSyncMap() does, while the reader pins and reads.
    constexpr std::uint64_t kPublishes = 20000;
    constexpr std::size_t kValues = 64;
    SlotHandover<Table> handover;
    std::atomic<bool> writerDone{false};
    std::thread writer([&] {
        for (std::uint64_t generation = 1; generation <= kPublishes; ++generation) {
            const std::size_t index = handover.freeSlot();
            handover.slot(index) =
                Table{.values = std::vector<double>(kValues, static_cast<double>(generation))};
            handover.publish(index, generation);
        }
        writerDone.store(true, std::memory_order_release);
    });

    Reads reads;
    while (!writerDone.load(std::memory_order_acquire)) {
        readRealtime(handover, kValues, reads);
    }
    writer.join();
    readRealtime(handover, kValues, reads);

    CHECK(reads.torn == 0);
    CHECK(reads.backwards == 0);
    CHECK(reads.confirmed > 0);
    CHECK(reads.lastGeneration == kPublishes);
}
