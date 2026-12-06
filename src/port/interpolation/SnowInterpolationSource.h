#pragma once

#include <cstddef>
#include <cstdint>

union Gfx;

struct SnowRecord {
    static constexpr int MaxParticles = 140;

    Gfx* dl = nullptr;
    float v1[3], v2[3], v3[3];
    std::int32_t mode;
    std::int16_t count;
    float positions[MaxParticles * 3];
};

// Each producer bank keeps its own copy until the next acquire of that bank.
class OwnedSnowInterpolationSource {
  public:
    void Reset() {
        mSerial = 0;
    }

    void Capture(std::uint64_t serial, const void* poolEnd, std::size_t tailBytes);

    const OwnedSnowInterpolationSource* ForTicket(std::uint64_t serial) const {
        return serial != 0 && serial == mSerial ? this : nullptr;
    }

    const SnowRecord& Previous() const {
        return mPrevious;
    }

    const SnowRecord& Current() const {
        return mCurrent;
    }

    bool ContainsCurrentDisplayList(std::size_t bytes) const;

  private:
    SnowRecord mPrevious{};
    SnowRecord mCurrent{};
    std::uint64_t mSerial = 0;
    std::uintptr_t mTailBegin = 0;
    std::uintptr_t mTailEnd = 0;
};
