#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// All event-writing calls are made by the game/render thread.
int SwitchTraceEnabled(void);
void SwitchTraceStart(void);
void SwitchTraceStartClockSampling(void);
void SwitchTracePollStart(void);
void SwitchTraceStop(void);
void SwitchTraceLogicBegin(void);
void SwitchTraceLogicTick(void);
void SwitchTraceLogicEnd(void);
void SwitchTraceSetKeyFrame(int keyFrame);
void SwitchTraceFrameBegin(void);
void SwitchTraceFrameEnd(void);
void SwitchTraceMarker(void);
void SwitchTraceOutput(uint32_t width, uint32_t height);
void SwitchTraceInternal(uint32_t width, uint32_t height);
void SwitchTraceViewport(uint32_t width, uint32_t height);
uint64_t SwitchTraceNow(void);
uint64_t SwitchTraceNsFromTick(uint64_t rawTick);
void SwitchTraceEvent(const char* name, uint64_t arg0, uint64_t arg1, uint64_t arg2);
void SwitchTraceEventAt(const char* name, uint64_t ns, uint64_t arg0, uint64_t arg1, uint64_t arg2);

#ifdef __cplusplus
}

class SwitchTraceSpan {
public:
    SwitchTraceSpan(const char* begin, const char* end, uint64_t arg0 = 0, uint64_t arg1 = 0)
        : mEnd(SwitchTraceEnabled() ? end : nullptr), mArg0(arg0), mArg1(arg1) {
        if (mEnd != nullptr) {
            SwitchTraceEvent(begin, mArg0, mArg1, 0);
        }
    }

    ~SwitchTraceSpan() {
        if (mEnd != nullptr) {
            SwitchTraceEvent(mEnd, mArg0, mArg1, 0);
        }
    }

    SwitchTraceSpan(const SwitchTraceSpan&) = delete;
    SwitchTraceSpan& operator=(const SwitchTraceSpan&) = delete;

private:
    const char* mEnd;
    uint64_t mArg0;
    uint64_t mArg1;
};

#endif
