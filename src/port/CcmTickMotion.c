#include "port/CcmTickMotion.h"

#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
#include <libultraship.h>
#include <stdio.h>
#include <string.h>

#include "fast/current_phase_witness.h"
#include "game/camera.h"
#include "game/game_init.h"
#include "game/level_update.h"
#include "game/rendering_graph_node.h"
#include "sm64.h"

extern u16 gRandomSeed16;

uint8_t gPhaseCcmProbeFlags;
uint32_t gPhaseCcmProbePush;
uint32_t gPhaseCcmProbeTick;

static bool has_marker(const char* name) {
    FILE* marker = fopen(name, "rb");
    if (marker == NULL) {
        return false;
    }
    fclose(marker);
    return true;
}

enum ReplayState { Dormant, Armed, Waiting, Playing, Terminal };

enum { NeutralLead = 210, RepeatCount = 3, WaitLimit = 240 };

struct MotionSpan {
    uint16_t ticks;
    uint16_t buttons;
    int8_t lx;
    int8_t rx;
};

static const struct MotionSpan sMotion[] = {
    { 11, 0, 84, 0 },
    { 24, 0, 0, 0 },
    { 11, 0, -85, 0 },
    { 37, 0, 0, 0 },
    { 17, R_CBUTTONS, 0, 84 },
    { 37, 0, 0, 0 },
    { 17, L_CBUTTONS, 0, -85 },
    { 23, 0, 0, 0 },
    { 5, A_BUTTON, 0, 0 },
    { 24, 0, 0, 0 },
};

enum { SpanCount = sizeof(sMotion) / sizeof(*sMotion) };

static const struct MotionSpan sNeutral = { 0, 0, 0, 0 };
static enum ReplayState sState;
static uint16_t sLeadTicks;
static uint16_t sSpanTicks;
static uint16_t sSpan;
static uint16_t sRepeat;
static uint32_t sMotionTick;
static uint32_t sEnterPush;
static uint32_t sStagedPush;
static uint32_t sLastCommittedPush;
static uint32_t sFlushAfterPush;
static uint16_t sBeforeArea;
static bool sStaged;
static struct CcmTickMotionReceipt sRows[RepeatCount * SpanCount + 2];
static size_t sRowCount;

static void emit(const char* reason) {
    for (size_t i = 0; i < sRowCount; ++i) {
        CcmTickMotionLogState(&sRows[i]);
    }
    if (reason == NULL) {
        CcmPanWitnessReport();
        CcmTextureSplitReport();
    }
    CcmTickMotionLogEvent(reason ? "abort" : "end", reason, sMotionTick,
                         reason ? gPhaseWitnessPush : sLastCommittedPush);
}

static void finish(const char* reason) {
    sState = Terminal;
    sStaged = false;
    // Let the last scored render pair complete before writing the buffered receipt.
    if (reason == NULL) {
        sFlushAfterPush = sLastCommittedPush + 2;
    } else {
        emit(reason);
    }
}

void CcmTickMotionArm(void) {
    if (sState != Dormant) {
        return;
    }
    if (!has_marker("./render96-ccm-tick-motion.on")) {
        return;
    }
    if (!gPhaseWitnessEnabled || !OwnedGameplayInputEnabled()) {
        finish("witness_or_owned_input");
        return;
    }
    if (has_marker("./render96-ccm-pan-workload.on")) {
        gPhaseCcmProbeFlags |= PhaseCcmProbeWorkload;
    }
    if (has_marker("./render96-ccm-pan-timing.on")) {
        gPhaseCcmProbeFlags |= PhaseCcmProbePan;
    }
    if (has_marker("./render96-ccm-pan-texture-split.on")) {
        gPhaseCcmProbeFlags |= PhaseCcmProbeTextureSplit;
    }
    sState = Armed;
    CcmTickMotionLogEvent("armed", NULL, 0, gPhaseWitnessPush);
}

void CcmTickMotionEnter(bool directEntry) {
    if (sState != Armed) {
        return;
    }
    if (!directEntry) {
        finish("entry");
        return;
    }
    sState = Waiting;
    sEnterPush = gPhaseWitnessPush;
    CcmTickMotionLogEvent("entry", NULL, 0, sEnterPush);
}

static bool pad_neutral(const OSContPad* pad) {
    return pad->button == 0 && pad->stick_x == 0 && pad->stick_y == 0 &&
           pad->right_stick_x == 0 && pad->right_stick_y == 0;
}

static void record(const char* kind, const struct MotionSpan* span) {
    struct CcmTickMotionReceipt* row = &sRows[sRowCount++];
    row->kind = kind;
    row->tick = sMotionTick;
    row->push = sStagedPush;
    row->timer = gGlobalTimer;
    row->areaBefore = sBeforeArea;
    row->areaAfter = gAreaUpdateCounter;
    row->rng = gRandomSeed16;
    row->buttons = span->buttons;
    row->lx = span->lx;
    row->rx = span->rx;
    row->down = gPlayer1Controller->buttonDown;
    row->pressed = gPlayer1Controller->buttonPressed;
    row->action = gMarioState->action;
    row->actionState = gMarioState->actionState;
    row->actionTimer = gMarioState->actionTimer;
    row->faceYaw = gMarioState->faceAngle[1];
    row->cameraMode = gLakituState.mode;
    row->cameraYaw = gLakituState.yaw;
    row->cameraRoll = gLakituState.roll;
    memcpy(row->marioPos, gMarioState->pos, sizeof(row->marioPos));
    memcpy(row->marioVel, gMarioState->vel, sizeof(row->marioVel));
    memcpy(row->cameraPos, gLakituState.pos, sizeof(row->cameraPos));
    memcpy(row->cameraFocus, gLakituState.focus, sizeof(row->cameraFocus));
}

void CcmTickMotionStage(struct GameplayControllerPacket* packet) {
    if (sState != Waiting && sState != Playing) {
        return;
    }
    if (!gPhaseWitnessEnabled || CVarGetInteger("gFrameAdvance", 0)) {
        finish("frame_state");
        return;
    }
    if (sStaged || (sLastCommittedPush != 0 && gPhaseWitnessPush != sLastCommittedPush + 1)) {
        finish("push_sequence");
        return;
    }
    if (!CcmTickMotionSceneReady(sLeadTicks == 0)) {
        if (sLeadTicks != 0 || gPhaseWitnessPush - sEnterPush > WaitLimit) {
            finish("scene");
        }
        return;
    }
    if (packet->read != GameplayInputSampled || !pad_neutral(&packet->pads[0])) {
        finish(packet->read == GameplayInputSampled ? "external_input" : "input_read");
        return;
    }

    const struct MotionSpan* span = sState == Playing ? &sMotion[sSpan] : &sNeutral;
    sStaged = true;
    sBeforeArea = gAreaUpdateCounter;
    sStagedPush = gPhaseWitnessPush;
    if (sState == Playing && sMotionTick == 0) {
        record("baseline", &sNeutral);
    }
    packet->pads[0].button = span->buttons;
    packet->pads[0].stick_x = span->lx;
    packet->pads[0].stick_y = 0;
    packet->pads[0].right_stick_x = span->rx;
    packet->pads[0].right_stick_y = 0;
}

void CcmTickMotionCommit(bool ticked) {
    if (sFlushAfterPush != 0 && gPhaseWitnessPush >= sFlushAfterPush) {
        sFlushAfterPush = 0;
        emit(NULL);
    }
    if (sState != Waiting && sState != Playing) {
        return;
    }
    if (!sStaged) {
        if (sLeadTicks != 0) {
            finish("input_cancelled");
        } else if (gPhaseWitnessPush - sEnterPush > WaitLimit) {
            finish("entry_timeout");
        }
        return;
    }
    sStaged = false;
    if (!ticked || gPhaseWitnessPush != sStagedPush || (uint16_t)(gAreaUpdateCounter - sBeforeArea) != 1 ||
        !CcmTickMotionSceneReady(false)) {
        finish("uncommitted_tick");
        return;
    }
    sLastCommittedPush = sStagedPush;
    if (sState == Waiting) {
        if (++sLeadTicks == NeutralLead) {
            sState = Playing;
        }
        return;
    }

    const struct MotionSpan* span = &sMotion[sSpan];
    if (gPhaseCcmProbeFlags != 0) {
        gPhaseCcmProbePush = sStagedPush;
        gPhaseCcmProbeTick = sMotionTick;
    }
    if (sSpanTicks == 0) {
        record("step", span);
    }
    const bool lastTick = sRepeat + 1 == RepeatCount && sSpan + 1 == SpanCount && sSpanTicks + 1 == span->ticks;
    if (lastTick) {
        record("final", span);
    }
    ++sMotionTick;
    if (lastTick) {
        finish(NULL);
    } else if (++sSpanTicks == span->ticks) {
        sSpanTicks = 0;
        if (++sSpan == SpanCount) {
            sSpan = 0;
            ++sRepeat;
        }
    }
}

#endif
