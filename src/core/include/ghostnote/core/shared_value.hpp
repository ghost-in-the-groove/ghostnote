// SPDX-License-Identifier: AGPL-3.0-or-later
// A value that copies share until one of them changes it (ADR-0051).
#pragma once

#include <atomic>
#include <cstddef>
#include <memory>
#include <utility>

namespace ghostnote::core {

/// Holds a T that its copies share: copying one increments a reference count
/// atomically, and the first change through a shared copy gives that copy a T
/// of its own. Release-acquire operations on the count order prior reads on
/// dropped copies before an in-place edit on the sole surviving copy. Threads
/// may read and copy one SharedValue while others change their own copies of
/// it. A moved-from SharedValue may only be assigned or destroyed.
template <typename T>
class SharedValue {
public:
    SharedValue() : block_(new Block()) {}
    explicit SharedValue(T value) : block_(new Block(std::move(value))) {}

    SharedValue(const SharedValue& other) noexcept : block_(other.block_) {
        if (block_ != nullptr) {
            block_->refs.fetch_add(1, std::memory_order_relaxed);
        }
    }

    SharedValue& operator=(const SharedValue& other) noexcept {
        if (this != &other) {
            Block* next = other.block_;
            if (next != nullptr) {
                next->refs.fetch_add(1, std::memory_order_relaxed);
            }
            release(std::exchange(block_, next));
        }
        return *this;
    }

    SharedValue(SharedValue&& other) noexcept : block_(std::exchange(other.block_, nullptr)) {}

    SharedValue& operator=(SharedValue&& other) noexcept {
        if (this != &other) {
            release(std::exchange(block_, std::exchange(other.block_, nullptr)));
        }
        return *this;
    }

    ~SharedValue() noexcept { release(block_); }

    [[nodiscard]] const T& get() const noexcept { return block_->value; }

    /// The T to change, copied first when another SharedValue shares it.
    [[nodiscard]] T& edit() {
        // An acquire load paired with release()'s acq_rel fetch_sub forms a
        // direct synchronizes-with edge before mutating the sole copy in place.
        if (block_->refs.load(std::memory_order_acquire) != 1) {
            Block* copy = new Block(block_->value);
            release(std::exchange(block_, copy));
        }
        return block_->value;
    }

    /// Whether `other` holds the same T, not only an equal one.
    [[nodiscard]] bool shares(const SharedValue& other) const noexcept {
        return block_ == other.block_;
    }

    /// Whether another handle currently references the same block.
    [[nodiscard]] bool isShared() const noexcept {
        return block_ != nullptr && block_->refs.load(std::memory_order_acquire) > 1;
    }

    /// Control header bytes kept beside T inside each allocated block.
    [[nodiscard]] static constexpr std::size_t controlBlockBytes() noexcept {
        return sizeof(Block) - sizeof(T);
    }

    friend bool operator==(const SharedValue& a, const SharedValue& b) {
        return a.block_ == b.block_ ||
               (a.block_ != nullptr && b.block_ != nullptr && a.block_->value == b.block_->value);
    }

private:
    struct Block {
        Block() = default;
        explicit Block(const T& initial) : value(initial) {}
        explicit Block(T&& initial) : value(std::move(initial)) {}

        std::atomic<std::size_t> refs{1};
        T value{};
    };

    static void release(Block* block) noexcept {
        if (block != nullptr && block->refs.fetch_sub(1, std::memory_order_acq_rel) == 1) {
            delete block;
        }
    }

    Block* block_ = nullptr;
};

/// An optional T that its copies share (ADR-0080). It is replaced as a whole,
/// never changed in place: copying one costs a reference count, and an empty
/// one only a null pointer. Two compare equal when they hold equal values.
template <typename T>
class SharedOptional {
public:
    SharedOptional() = default;
    explicit SharedOptional(T value) : value_(std::make_shared<const T>(std::move(value))) {}

    [[nodiscard]] bool hasValue() const noexcept { return value_ != nullptr; }
    explicit operator bool() const noexcept { return hasValue(); }

    /// The value; only when there is one.
    [[nodiscard]] const T& operator*() const noexcept { return *value_; }
    [[nodiscard]] const T* operator->() const noexcept { return value_.get(); }

    void reset() noexcept { value_.reset(); }

    friend bool operator==(const SharedOptional& a, const SharedOptional& b) {
        return a.value_ == b.value_ || (a.value_ && b.value_ && *a.value_ == *b.value_);
    }

private:
    std::shared_ptr<const T> value_;
};

} // namespace ghostnote::core
