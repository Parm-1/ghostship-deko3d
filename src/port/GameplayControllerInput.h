#pragma once

#include <libultraship/libultra/controller.h>

#ifdef __cplusplus
const OSContPad* InputViewer_GetPads();
#endif

#ifdef __IOS__
#ifdef __cplusplus
extern "C"
#endif
void InstallIPadCameraBindings(void);
#endif

#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
#include <libultraship/libultra/os.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

enum GameplayInputReadDisposition {
    GameplayInputCancelled,
    GameplayInputNoBits,
    GameplayInputSampled,
    GameplayInputDebugger,
};

struct GameplayControllerPacket {
    enum GameplayInputReadDisposition read;
    OSContPad pads[MAXCONTROLLERS];
};

struct Controller;

bool OwnedGameplayInputEnabled(void);
void OwnedGameplayInputCapture(struct GameplayControllerPacket* packet, bool hasControllers);
void OwnedGameplayInputConsume(const struct GameplayControllerPacket* packet);
void OwnedGameplayInputFinish(enum GameplayInputReadDisposition read, bool ticked, const OSContPad* raw,
                              const OSContPad* gamePads, const struct Controller* player);

#ifdef __cplusplus
}
#endif
#endif
