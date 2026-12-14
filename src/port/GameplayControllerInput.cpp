#include "GameplayControllerInput.h"

#include "ShipCompat.h"
#include <libultraship/controller/controldeck/ControlDeck.h>

#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
#include "OwnedGraphicsFrame.h"
#include "ui/TouchControls.h"
#include <fast/current_phase_witness.h>
#include <spdlog/spdlog.h>
#include <cstddef>
#include <cstring>
#endif

#ifdef __IOS__
#include <ship/config/ConsoleVariable.h>
#include <ship/controller/controldevice/controller/Controller.h>
#include <ship/controller/controldevice/controller/mapping/sdl/SDLAxisDirectionToButtonMapping.h>
#include <ship/controller/controldevice/controller/mapping/sdl/SDLButtonToButtonMapping.h>

extern "C" void InstallIPadCameraBindings(void) {
    auto deck = ShipCompat::GetControlDeck();
    auto settings = ShipCompat::GetConsoleVariables();
    constexpr auto layoutVersion = "gSettings.IPadCameraLayoutVersion";
    if (settings->GetInteger(layoutVersion, 0) >= 2) {
        return;
    }
    constexpr uint8_t port = 0;
    auto controller = deck->GetControllerByPort(port);
    const auto button = [&](int mask, SDL_GameControllerButton input) {
        return std::make_shared<Ship::SDLButtonToButtonMapping>(port, mask, input, deck, settings);
    };
    const auto axis = [&](int mask, SDL_GameControllerAxis input, int direction) {
        return std::make_shared<Ship::SDLAxisDirectionToButtonMapping>(port, mask, input, direction, deck, settings);
    };
    const auto remove = [&](int mask, const auto& mapping) {
        auto target = controller->GetButton(mask);
        const auto id = mapping->GetButtonMappingId();
        if (target->GetButtonMappingById(id)) {
            target->ClearButtonMapping(id);
        }
    };
    const auto add = [&](int mask, const auto& mapping) {
        auto target = controller->GetButton(mask);
        mapping->SaveToConfig();
        target->AddButtonMapping(mapping);
        target->SaveButtonMappingIdsToConfig();
    };
    struct DirectionBinding {
        int dpad;
        int camera;
        SDL_GameControllerButton input;
        SDL_GameControllerAxis stickAxis;
        int direction;
    };
    constexpr DirectionBinding directions[] = {
        { BTN_DUP, BTN_CUP, SDL_CONTROLLER_BUTTON_DPAD_UP, SDL_CONTROLLER_AXIS_RIGHTY, -1 },
        { BTN_DDOWN, BTN_CDOWN, SDL_CONTROLLER_BUTTON_DPAD_DOWN, SDL_CONTROLLER_AXIS_RIGHTY, 1 },
        { BTN_DLEFT, BTN_CLEFT, SDL_CONTROLLER_BUTTON_DPAD_LEFT, SDL_CONTROLLER_AXIS_RIGHTX, -1 },
        { BTN_DRIGHT, BTN_CRIGHT, SDL_CONTROLLER_BUTTON_DPAD_RIGHT, SDL_CONTROLLER_AXIS_RIGHTX, 1 },
    };
    for (const auto& binding : directions) {
        remove(binding.camera, button(binding.camera, binding.input));
        add(binding.dpad, button(binding.dpad, binding.input));
        add(binding.camera, axis(binding.camera, binding.stickAxis, binding.direction));
    }
    remove(BTN_R, axis(BTN_R, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 1));
    add(BTN_R, button(BTN_R, SDL_CONTROLLER_BUTTON_RIGHTSTICK));
    add(BTN_Z, axis(BTN_Z, SDL_CONTROLLER_AXIS_TRIGGERLEFT, 1));
    add(BTN_Z, axis(BTN_Z, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 1));
    // Retire the old Free Orbit selection on existing installs.
    for (const char* key : { "gEnhancements.Camera.DefaultMode", "gEnhancements.Camera.AlternateMode" }) {
        if (settings->GetInteger(key, 0) == 3) {
            settings->SetInteger(key, 0);
        }
    }
    settings->SetInteger(layoutVersion, 2);
    settings->Save();
}
#endif

namespace {
const OSContPad* DeckViewerPads() {
    return std::dynamic_pointer_cast<LUS::ControlDeck>(ShipCompat::GetControlDeck())->GetPads();
}

#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
// The deck retains its destination pointer after the read. Keep the address
// stable on the window side for the lifetime of the deck.
OSContPad sWindowControllerPads[MAXCONTROLLERS];
OSContPad sViewerControllerPads[MAXCONTROLLERS];
bool sViewerHasPads;
#endif
} // namespace

const OSContPad* InputViewer_GetPads() {
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
    if (OwnedGameplayInputEnabled()) {
        return sViewerHasPads ? sViewerControllerPads : nullptr;
    }
#endif
    return DeckViewerPads();
}

#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
static_assert(MAXCONTROLLERS == 4 && sizeof(OSContPad) == 20);
static_assert(offsetof(OSContPad, err_no) == 4 && offsetof(OSContPad, gyro_x) == 8 &&
              offsetof(OSContPad, gyro_y) == 12 && offsetof(OSContPad, right_stick_x) == 16 &&
              offsetof(OSContPad, right_stick_y) == 17);

extern "C" bool OwnedGameplayInputEnabled(void) {
    return UseOwnedGraphicsFrames();
}

extern "C" void OwnedGameplayInputCapture(GameplayControllerPacket* packet, bool hasControllers) {
    if (!hasControllers) {
        packet->read = GameplayInputNoBits;
        return;
    }

    osContGetReadData(sWindowControllerPads);
    TouchControls_ApplyPad(sWindowControllerPads);
    std::memcpy(packet->pads, sWindowControllerPads, sizeof(packet->pads));
    packet->read = GameplayInputSampled;
}

namespace {
struct ControllerReceipt {
    GameplayInputReadDisposition read;
    bool ticked;
    uint16_t rawButton;
    int8_t rawX;
    int8_t rawY;
    int8_t rawRightX;
    int8_t rawRightY;
    uint16_t down;
    uint16_t pressed;
    int16_t x;
    int16_t y;
    int16_t rightX;
    int16_t rightY;
    bool viewer;

    bool operator==(const ControllerReceipt&) const = default;
};
} // namespace

extern "C" void OwnedGameplayInputFinish(GameplayInputReadDisposition read, bool ticked, const OSContPad* raw,
                                        const OSContPad* gamePads, const Controller* player) {
    if (read == GameplayInputSampled || read == GameplayInputNoBits) {
        // Publish the post-demo game values for the renderer. The deck keeps
        // its pointer through later blocks, but it starts null before any
        // unblocked read has populated it.
        sViewerHasPads = DeckViewerPads() != nullptr;
        if (sViewerHasPads) {
            std::memcpy(sViewerControllerPads, gamePads, sizeof(sViewerControllerPads));
        }
    }

    if (!gPhaseWitnessEnabled) {
        return;
    }
    static uint64_t serial = 0;
    static unsigned rows = 0;
    static ControllerReceipt previous{};
    ++serial;
    if (rows == 512) {
        return;
    }
    const OSContPad empty{};
    if (!raw) {
        raw = &empty;
    }
    const ControllerReceipt receipt{
        read, ticked, raw->button, raw->stick_x, raw->stick_y, raw->right_stick_x, raw->right_stick_y,
        player->buttonDown, player->buttonPressed, player->rawStickX, player->rawStickY, player->rawStick2X,
        player->rawStick2Y, sViewerHasPads,
    };
    if (rows != 0 && previous == receipt) {
        return;
    }
    ++rows;
    previous = receipt;
    constexpr const char* dispositions[] = { "cancelled", "no_bits", "sampled", "debugger" };
    SPDLOG_WARN("Owned controller input serial={} push={} read={} ticked={} raw_button={:04x} raw_x={} raw_y={} "
                "raw_rx={} raw_ry={} down={:04x} pressed={:04x} x={} y={} rx={} ry={} viewer={}",
                serial, gPhaseWitnessPush, dispositions[read], ticked, receipt.rawButton, receipt.rawX, receipt.rawY,
                receipt.rawRightX, receipt.rawRightY, receipt.down, receipt.pressed, receipt.x, receipt.y,
                receipt.rightX, receipt.rightY, receipt.viewer);
}
#endif
