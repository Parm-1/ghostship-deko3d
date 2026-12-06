#pragma once

#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(ENABLE_SCRIPTING)
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

void CcmTexturePrefetchOnWarp(int16_t level, int16_t area);
void CcmTexturePrefetchOnSelector(int16_t level);
void CcmTexturePrefetchOnAreaExit(void);

#ifdef __cplusplus
}
#endif
#endif
