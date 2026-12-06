#pragma once

#include "interpolation/FrameInterpolation.h"
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D)
#include "interpolation/InterpolationResultArena.h"
#endif
#include <memory>
#include <vector>

namespace Fast {
class Fast3dWindow;
}

struct OwnedGraphicsFrame;

// The constructor prepares the complete ordered slot maps. Consume uses those
// maps once. An owned schedule must stay inside its graphics bank read lease.
class GraphicsFrameSchedule {
  public:
    explicit GraphicsFrameSchedule(Gfx* commands);
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
    explicit GraphicsFrameSchedule(OwnedGraphicsFrame& ownedFrame);
#endif

    GraphicsFrameSchedule(const GraphicsFrameSchedule&) = delete;
    GraphicsFrameSchedule& operator=(const GraphicsFrameSchedule&) = delete;

    size_t SlotCount() const { return mSlots.size(); }
    void Consume();

  private:
    GraphicsFrameSchedule(Gfx* commands, OwnedGraphicsFrame* ownedFrame);

    Gfx* const mCommands;
    OwnedGraphicsFrame* const mOwnedFrame;
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D)
    // Destroy maps before releasing their nodes and snow payload storage.
    std::optional<InterpolationResultArena> mArena;
#endif
    std::vector<FrameInterpolationResult> mSlots;
    std::shared_ptr<Fast::Fast3dWindow> mWindow;
    int mScheduledFps;
    int mWindowFps = 0;
    bool mConsumed = false;
};
