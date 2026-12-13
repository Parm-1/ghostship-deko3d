#include <libultraship.h>

#include <fast/interpreter.h>
#include "Engine.h"
#include "OwnedGraphicsFrame.h"
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
#include "fast/current_phase_witness.h"
#include "GraphicsFrameSchedule.h"
#include <libultraship/bridge/gfxdebuggerbridge.h>
#include <ship/log/Logger.h>
#include <cstdio>
#include <cstdlib>
#endif
#ifdef GHOSTSHIP_SWITCH_TRACE
#include "SwitchTrace.h"
#endif
#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#endif
#if defined(__EMSCRIPTEN__) || defined(__IOS__)
#include <SDL2/SDL.h>
#endif
#ifdef __EMSCRIPTEN__
#include "port/web/WebUtils.h"
#endif
#ifdef __ANDROID__
// The packaged game data is unpacked before this process starts rather than
// from here: extracting the ROM needs config.yml and assets/ymls already on
// disk. See android/app/src/main/java/com/ghostship/android/GameAssets.kt.
#include <SDL2/SDL_main.h>
#endif

extern "C" {
#include "audio/external.h"
#include "buffers/buffers.h"
#include "game/game_init.h"
#include "sm64.h"
}

extern "C" void alloc_pool(void) {
    static u64 pool[1024 * 1024 * 4];
    main_pool_init(pool, pool + sizeof(pool) / sizeof(pool[0]));
    gEffectsMemoryPool = mem_pool_init(0x4000, MEMORY_POOL_LEFT);
}

#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
bool UseOwnedGraphicsFrames() {
    static const bool enabled = [] {
        if (FILE* marker = std::fopen("./owned-graphics-frame.on", "r")) {
            std::fclose(marker);
            return true;
        }
        return false;
    }();
    return enabled;
}

namespace {
GfxPool sAlternateGfxPool;
GfxPool* const sGfxPools[] = { &gGfxPools[0], &sAlternateGfxPool };
GraphicsFrameBankState sGraphicsFrameBanks;
int sShadowProducerBank = -1;
InterpolationResultArena::Scratch sGraphicsFrameInterpolation[2];
OwnedGraphicsUniforms sGraphicsFrameUniforms[2];
OwnedSnowInterpolationSource sGraphicsFrameSnow[2];

int GraphicsBank(const GfxPool* pool) {
    return pool == sGfxPools[0] ? 0 : pool == sGfxPools[1] ? 1 : -1;
}

class GraphicsFrameReadLease {
  public:
    explicit GraphicsFrameReadLease(GraphicsFrameBankState::Ticket ticket) : mTicket(ticket) {}
    GraphicsFrameReadLease(const GraphicsFrameReadLease&) = delete;
    GraphicsFrameReadLease& operator=(const GraphicsFrameReadLease&) = delete;
    ~GraphicsFrameReadLease() {
        if (!sGraphicsFrameBanks.Release(mTicket)) {
            std::abort();
        }
    }

  private:
    GraphicsFrameBankState::Ticket mTicket;
};

void LogGraphicsFrame(const char* path, const std::optional<GraphicsFrameBankState::Ticket>& ticket,
                      const OwnedGraphicsFrame* frame, size_t generatedSlots = 0) {
    if (!gPhaseWitnessEnabled || (gPhaseWitnessPush > 2 && gPhaseWitnessPush % PhaseFlushPeriod != 0)) {
        return;
    }
    SPDLOG_WARN("Owned graphics frame push={} path={} bank={} ticket={} command_bytes={} tail_bytes={} "
                "midpoint={} original={} attempted={} rendered={} mtx={} dl={}",
                gPhaseWitnessPush, path, ticket ? ticket->bank : -1, ticket ? ticket->serial : 0,
                ticket ? ticket->commandBytes : 0, ticket ? ticket->tailBytes : 0, frame ? frame->midpoint : 0,
                frame ? frame->original : 0, frame ? frame->attempted : 0, frame ? frame->rendered : 0,
                frame ? frame->matrices : 0, frame ? frame->displayLists : 0);
    if (ticket && frame && frame->gameUniforms && frame->midpoint == 1 && frame->original == 1 &&
        frame->attempted == 2 && frame->rendered == 2) {
        SPDLOG_WARN("Owned graphics uniforms push={} bank={} ticket={} mask={} midpoint={} original={}",
                    gPhaseWitnessPush, ticket->bank, ticket->serial, frame->gameUniforms->WrittenMask(),
                    frame->midpoint, frame->original);
    }
    if (ticket && frame) {
        SPDLOG_WARN("Owned graphics snow source push={} bank={} ticket={} captured={} midpoint_substitution={}",
                    gPhaseWitnessPush, ticket->bank, ticket->serial, frame->snowSource != nullptr,
                    frame->renderedOwnedSnow);
        SPDLOG_WARN("Owned graphics prepared frame push={} bank={} ticket={} producer=dispatch generated={} returned={}",
                    gPhaseWitnessPush, frame->ticket.bank, frame->ticket.serial, generatedSlots, frame->rendered);
    }
}
} // namespace

const float* OwnedGraphicsFrameStoreGameUniform(uint8_t index, const float values[4]) {
    const auto& sealed = sGraphicsFrameBanks.Sealed();
    if (!UseOwnedGraphicsFrames() || !sealed || GfxDebuggerIsDebugging() || GfxDebuggerIsDebuggingRequested()) {
        return values;
    }
    return sGraphicsFrameUniforms[sealed->bank].Copy(index, values);
}

#if !defined(USE_GBI_TRACE)
extern "C" void RetireOwnedShadowBank(int bank);
extern "C" void BeginOwnedShadowScene(int bank);
extern "C" void EndOwnedShadowScene();

extern "C" void OwnedGraphicsBeginShadowScene(const GfxPool* pool) {
    // Select only the bank currently assigned to the producer. Its previous
    // contents have already been retired by Acquire.
    const int bank = GraphicsBank(pool);
    if (sShadowProducerBank == bank && bank >= 0 && UseOwnedGraphicsFrames() && !GfxDebuggerIsDebugging() && !GfxDebuggerIsDebuggingRequested()) {
        BeginOwnedShadowScene(bank);
    }
}

extern "C" void OwnedGraphicsEndShadowScene() {
    EndOwnedShadowScene();
}
#endif

extern "C" GfxPool* OwnedGraphicsFrameAcquirePool(void) {
    if (!UseOwnedGraphicsFrames()) {
        return nullptr;
    }
    const int bank = sGraphicsFrameBanks.Acquire();
    sShadowProducerBank = bank;
    if (bank < 0) {
        std::abort();
    }
#if !defined(USE_GBI_TRACE)
    RetireOwnedShadowBank(bank);
#endif
    sGraphicsFrameUniforms[bank].Reset();
    sGraphicsFrameSnow[bank].Reset();
    return sGfxPools[bank];
}

extern "C" void OwnedGraphicsFrameSealPool(GfxPool* pool, const u8* tail) {
    if (!UseOwnedGraphicsFrames()) {
        return;
    }
    const uintptr_t start = reinterpret_cast<uintptr_t>(pool->buffer);
    const uintptr_t address = reinterpret_cast<uintptr_t>(tail);
    const size_t capacity = sizeof(pool->buffer);
    sShadowProducerBank = -1;
    const SPTask& task = pool->spTask;
    if (address < start || address - start > capacity || reinterpret_cast<uintptr_t>(task.task.t.data_ptr) != start ||
        !sGraphicsFrameBanks.Seal(GraphicsBank(pool), task.task.t.data_size, capacity - (address - start), capacity,
                                  sizeof(Gfx))) {
        std::abort();
    }
}

extern "C" GfxPool* OwnedGraphicsFramePublishPool(GfxPool* current) {
    if (!UseOwnedGraphicsFrames()) {
        return current;
    }
    const bool fresh = sGraphicsFrameBanks.Sealed().has_value();
    const auto published = sGraphicsFrameBanks.Publish();
    if (fresh) {
        sGraphicsFrameUniforms[published->bank].Publish(published->serial);
        auto& pool = *sGfxPools[published->bank];
        sGraphicsFrameSnow[published->bank].Capture(published->serial, pool.buffer + sizeof(pool.buffer) / sizeof(Gfx),
                                                    published->tailBytes);
    }
    return published ? sGfxPools[published->bank] : current;
}
#endif

extern "C" void exec_display_list(SPTask* spTask) {
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
    if (UseOwnedGraphicsFrames()) {
        const int bank = spTask == &sGfxPools[0]->spTask ? 0 : spTask == &sGfxPools[1]->spTask ? 1 : -1;
        const bool debugger = GfxDebuggerIsDebugging() || GfxDebuggerIsDebuggingRequested();
        auto ticket = sGraphicsFrameBanks.Begin(bank, debugger);
        if (ticket) {
            // Hooks between sealing and publication still run synchronously.
            // Confirm the actual task is the sealed root before using the bank.
            Gfx* commands = sGfxPools[bank]->buffer;
            if (reinterpret_cast<Gfx*>(spTask->task.t.data_ptr) != commands ||
                spTask->task.t.data_size != ticket->commandBytes) {
                std::abort();
            }
            GraphicsFrameReadLease lease(*ticket);
            OwnedGraphicsFrame frame{ *ticket, commands, sGraphicsFrameInterpolation[bank] };
            frame.gameUniforms = sGraphicsFrameUniforms[bank].ForTicket(ticket->serial);
            frame.snowSource = sGraphicsFrameSnow[bank].ForTicket(ticket->serial);
            size_t generatedSlots;
            {
                GraphicsFrameSchedule prepared(frame);
                generatedSlots = prepared.SlotCount();
                prepared.Consume();
            }
            LogGraphicsFrame("owned", frame.ticket, &frame, generatedSlots);
            return;
        }
        GameEngine::ProcessGfxCommands(reinterpret_cast<Gfx*>(spTask->task.t.data_ptr));
        auto latest = sGraphicsFrameBanks.Latest();
        if (latest && latest->bank != bank) {
            latest.reset();
        }
        LogGraphicsFrame(debugger ? "debug" : latest ? "replay" : "unpublished", latest, nullptr);
        return;
    }
#endif
    GameEngine::ProcessGfxCommands((Gfx*)spTask->task.t.data_ptr);
}

void push_frame() {
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
    if (gPhaseWitnessEnabled) {
        PhaseWitnessBeginPush();
    }
#endif
#ifdef GHOSTSHIP_SWITCH_TRACE
    SwitchTracePollStart();
#endif
    GameEngine::StartAudioFrame();
#ifdef GHOSTSHIP_SWITCH_TRACE
    {
        const SwitchTraceSpan wait("audio_wait_begin", "audio_wait_end");
        GameEngine::EndAudioFrame();
    }
#else
    GameEngine::EndAudioFrame();
#endif
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
    PhaseWitnessMark(PhaseAudioReady, 0, 0);
#endif
    GameEngine::Instance->StartFrame();
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
    PhaseWitnessMark(PhaseAppReady, 0, 0);
#endif
    thread5_iteration();
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
    if (gPhaseWitnessEnabled) {
        PhaseWitnessFinishPush();
    }
#endif
#ifdef __EMSCRIPTEN__
    static uint32_t lastSync = 0;
    const uint32_t now = SDL_GetTicks();
    if (now - lastSync > 5000) {
        lastSync = now;
        WebCache_Save();
    }
#endif
}

#if defined(__APPLE__) && !defined(__IOS__)
#include <execinfo.h>
#include <csignal>
static void GhostshipCrashTrace(int sig) {
    void* frames[64];
    int n = backtrace(frames, 64);
    backtrace_symbols_fd(frames, n, 2);
    _exit(128 + sig);
}
#endif

#ifdef _WIN32
int SDL_main(int argc, char** argv) {
#else
int main(int argc, char* argv[]) {
#endif
#if defined(__APPLE__) && !defined(__IOS__)
    // Disable the macOS "press and hold" accent/diacritic popup for this app. SDL keeps a Cocoa text
    // input context active, so holding a movement key is interpreted as holding a letter key in a text
    // field, and macOS shows the accent picker instead of repeating it. Per-app equivalent of
    // `defaults write -app <App> ApplePressAndHoldEnabled -bool false`; key repeat still works.
    CFPreferencesSetAppValue(CFSTR("ApplePressAndHoldEnabled"), kCFBooleanFalse, kCFPreferencesCurrentApplication);
    CFPreferencesAppSynchronize(kCFPreferencesCurrentApplication);
    signal(SIGSEGV, GhostshipCrashTrace);
    signal(SIGBUS, GhostshipCrashTrace);
#endif
#ifdef __EMSCRIPTEN__
    WebCache_Mount("/storage");
    WebCache_Load();
#endif
#ifdef GHOSTSHIP_SWITCH_TRACE
    SwitchTraceStart();
#endif
    GameEngine::Create(argc, argv);
#ifdef GHOSTSHIP_SWITCH_TRACE
    SwitchTraceStartClockSampling();
#endif
    alloc_pool();
    audio_init();
    sound_init();
    thread5_game_loop();
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
    PhaseWitnessStart();
#endif
    while (WindowIsRunning()) {
#ifdef __IOS__
        SDL_PumpEvents();
        GameEngine::SyncIPadAudioOutput();
        if (!GameEngine::IsIPadActive()) {
            // Keep receiving foreground events without running game or graphics frames.
            SDL_Delay(25);
            continue;
        }
#endif
        push_frame();
    }
#ifdef GHOSTSHIP_SWITCH_TRACE
    SwitchTraceStop();
#endif
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
    PhaseWitnessStop();
#endif
    GameEngine::Instance->Destroy();
#ifdef __EMSCRIPTEN__
    // Destroy() wrote the config; the periodic sync in push_frame() has stopped, so push it to
    // browser storage now or the last fullscreen/window state is lost on the next visit. Not
    // awaited: the write finishes in the page after the runtime exits.
    WebCache_SaveNoWait();
#endif
    return 0;
}
