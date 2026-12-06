#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

// Two fixed producer banks on the same synchronous gameplay/render thread.
// A freshly written bank may be leased exactly once. The latest published
// bank remains available for synchronous debugger and frame-advance replay.
class GraphicsFrameBankState {
  public:
    struct Ticket {
        int bank;
        uint64_t serial;
        size_t commandBytes;
        size_t tailBytes;
    };

    int Acquire() {
        if (mBuilding >= 0 || mReady || mReading) {
            return -1;
        }
        mBuilding = mLatest && mLatest->bank == 0 ? 1 : 0;
        return mBuilding;
    }

    bool Seal(int bank, size_t commandBytes, size_t tailBytes, size_t capacity, size_t wordBytes) {
        if (mBuilding < 0 || mBuilding != bank || mSealed || commandBytes == 0 || commandBytes > capacity ||
            wordBytes == 0 || commandBytes % wordBytes != 0 || tailBytes > capacity - commandBytes) {
            return false;
        }
        mSealed = Ticket{ bank, 0, commandBytes, tailBytes };
        return true;
    }

    // No new sealed task means the gameplay producer did not tick. Return the
    // last committed SPTask, without exposing the abandoned bank to rendering.
    std::optional<Ticket> Publish() {
        if (mSealed) {
            mSealed->serial = ++mSerial;
            mLatest = mReady = mSealed;
            mSealed.reset();
        }
        mBuilding = -1;
        return mLatest;
    }

    std::optional<Ticket> Begin(int bank, bool debugger) {
        if (mReading || !mReady || mReady->bank != bank) {
            return std::nullopt;
        }
        const Ticket next = *mReady;
        mReady.reset();
        if (debugger) {
            return std::nullopt;
        }
        mReading = next;
        return next;
    }

    bool Release(const Ticket& ticket) {
        if (!mReading || ticket.bank != mReading->bank || ticket.serial != mReading->serial) {
            return false;
        }
        mReading.reset();
        return true;
    }

    const std::optional<Ticket>& Sealed() const {
        return mSealed;
    }

    const std::optional<Ticket>& Latest() const {
        return mLatest;
    }

  private:
    int mBuilding = -1;
    uint64_t mSerial = 0;
    std::optional<Ticket> mSealed;
    std::optional<Ticket> mLatest;
    std::optional<Ticket> mReady;
    std::optional<Ticket> mReading;
};
