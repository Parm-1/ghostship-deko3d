#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <memory_resource>
#include <optional>

class InterpolationResultArena {
  public:
    struct Scratch {
        alignas(std::max_align_t) std::array<std::byte, 128 * 1024> bytes{};
        std::atomic_flag inUse{};
    };

    explicit InterpolationResultArena(Scratch& scratch,
                                      std::pmr::memory_resource* upstream = std::pmr::get_default_resource())
        : scratch(scratch), upstream(upstream), scratchAcquired(!scratch.inUse.test_and_set(std::memory_order_acquire)) {
        if (scratchAcquired) {
            arena.emplace(scratch.bytes.data(), scratch.bytes.size(), upstream);
        }
    }

    ~InterpolationResultArena() {
        arena.reset();
        if (scratchAcquired) {
            scratch.inUse.clear(std::memory_order_release);
        }
    }

    std::pmr::memory_resource* Resource() {
        return arena ? &*arena : upstream;
    }

    // Raw schedule payloads need bulk release even when bank scratch is busy.
    std::pmr::monotonic_buffer_resource& OwnedResource() {
        if (!arena) {
            arena.emplace(upstream);
        }
        return *arena;
    }

  private:
    Scratch& scratch;
    std::pmr::memory_resource* upstream;
    bool scratchAcquired;
    std::optional<std::pmr::monotonic_buffer_resource> arena;
};
