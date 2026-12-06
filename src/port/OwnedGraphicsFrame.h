#pragma once

#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)

#include "types.h"

#ifdef __cplusplus
#include "GraphicsFrameBankState.h"
#include "interpolation/InterpolationResultArena.h"
#include "interpolation/SnowInterpolationSource.h"
#include <cstdint>
#include <cstring>

bool UseOwnedGraphicsFrames();

// Game-produced shader registers only. A sealed bank keeps these bytes
// until it is acquired again; only a complete published packet is exposed.
class OwnedGraphicsUniforms {
  public:
    static constexpr uint8_t FirstRegister = 2;
    static constexpr uint8_t LastRegister = 7;
    static constexpr uint32_t CompleteMask = ((1u << (LastRegister + 1)) - 1) & ~((1u << FirstRegister) - 1);

    void Reset() {
        mWrittenMask = 0;
        mSerial = 0;
    }

    const float* Copy(uint8_t index, const float values[4]) {
        if (index < FirstRegister || index > LastRegister) {
            return values;
        }
        auto& destination = mValues[index - FirstRegister];
        std::memcpy(destination, values, sizeof(destination));
        mWrittenMask |= 1u << index;
        return destination;
    }

    void Publish(uint64_t serial) {
        mSerial = mWrittenMask == CompleteMask ? serial : 0;
    }

    const OwnedGraphicsUniforms* ForTicket(uint64_t serial) const {
        return serial != 0 && serial == mSerial ? this : nullptr;
    }

    uint32_t WrittenMask() const {
        return mWrittenMask;
    }

  private:
    float mValues[LastRegister - FirstRegister + 1][4]{};
    uint32_t mWrittenMask = 0;
    uint64_t mSerial = 0;
};

// Preserve the synchronous setter boundary. On an admitted bank its argument
// comes from the captured bytes, otherwise the original pointer is returned.
const float* OwnedGraphicsFrameStoreGameUniform(uint8_t index, const float values[4]);

struct OwnedGraphicsFrame {
    const GraphicsFrameBankState::Ticket ticket;
    Gfx* const commands;
    InterpolationResultArena::Scratch& interpolation;
    size_t midpoint = 0;
    size_t original = 0;
    size_t attempted = 0;
    size_t rendered = 0;
    size_t matrices = 0;
    size_t displayLists = 0;
    const OwnedGraphicsUniforms* gameUniforms = nullptr;
    const OwnedSnowInterpolationSource* snowSource = nullptr;
    bool renderedOwnedSnow = false;
};

extern "C" {
#endif

struct GfxPool;

void OwnedGameplayViewportBegin(void);
void OwnedGameplayViewportEnd(void);

// Null means the opt-in marker is off and the original single pool applies.
struct GfxPool* OwnedGraphicsFrameAcquirePool(void);
void OwnedGraphicsFrameSealPool(struct GfxPool* pool, const u8* tail);
struct GfxPool* OwnedGraphicsFramePublishPool(struct GfxPool* current);

#ifdef __cplusplus
}
#endif

#endif
