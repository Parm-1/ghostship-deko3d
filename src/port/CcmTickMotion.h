#pragma once

#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)

#include "port/GameplayControllerInput.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct CcmTickMotionReceipt {
    const char* kind;
    uint32_t tick;
    uint32_t push;
    uint32_t timer;
    uint16_t areaBefore;
    uint16_t areaAfter;
    uint16_t rng;
    uint16_t buttons;
    int8_t lx;
    int8_t rx;
    uint16_t down;
    uint16_t pressed;
    uint32_t action;
    uint16_t actionState;
    uint16_t actionTimer;
    int16_t faceYaw;
    uint8_t cameraMode;
    int16_t cameraYaw;
    int16_t cameraRoll;
    uint32_t marioPos[3];
    uint32_t marioVel[3];
    uint32_t cameraPos[3];
    uint32_t cameraFocus[3];
};

void CcmTickMotionArm(void);
void CcmTickMotionEnter(bool directEntry);
bool CcmTickMotionSceneReady(bool first);
void CcmTickMotionStage(struct GameplayControllerPacket* packet);
void CcmTickMotionCommit(bool ticked);

void CcmTickMotionLogState(const struct CcmTickMotionReceipt* row);
void CcmTickMotionLogEvent(const char* event, const char* reason, uint32_t count, uint32_t push);

#ifdef __cplusplus
}
#endif

#endif
