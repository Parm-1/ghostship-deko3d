#include "Engine.h"
#include "GraphicsFrameSchedule.h"
#include "OwnedGraphicsFrame.h"
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
#include "fast/current_phase_witness.h"
#endif
#ifdef GHOSTSHIP_SWITCH_TRACE
#include "SwitchTrace.h"
#endif
#include <ship/window/gui/IconsFontAwesome4.h>
#include "ModAudio.h"
#include "ShipCompat.h"
#include "ui/GhostshipGui.hpp"
#if !defined(__SWITCH__) && !defined(__WIIU__)
#include "GameExtractor.h"
#include "Companion.h"
#endif
#ifdef __EMSCRIPTEN__
#include "port/web/WebUtils.h"
#endif
#include "port/console/LogFeed.h"
#include "ShipInit.hpp"
#include "port/importer/AnimationFactory.h"
#include "port/importer/AudioBankFactory.h"
#include "port/importer/TrajectoryFactory.h"
#include "port/importer/MovtexFactory.h"
#include "port/importer/MovtexQuadFactory.h"
#include "port/importer/PaintingFactory.h"
#include "port/importer/AudioSampleFactory.h"
#include "port/importer/AudioSequenceFactory.h"
#include "port/importer/DialogFactory.h"
#include "port/importer/DictionaryFactory.h"
#include "port/importer/VertexFactory.h"
#include "port/importer/WallDisplayListFactory.h"
#include "port/importer/ResourceType.h"
#include "port/interpolation/FrameInterpolation.h"
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D)
#include "fast/backends/gfx_deko3d.h"
#include "port/CcmTexturePrefetch.h"
#include "port/CcmTickMotion.h"
#include <cstdio>
#include <type_traits>
#ifndef GHOSTSHIP_SWITCH_TRACE
#include <bit>
#endif
#endif
#include "audio/GameAudio.h"
#include "texts_table.h"
#include "port/ui/cvar_prefixes.h"
#include "port/mods/PortEnhancements.h"
#include "port/events/Events.h"
#include "port/console/DevConsole.h"
#include <fast/Fast3dWindow.h>
#include <fast/interpreter.h>
#include <SDL2/SDL.h>
#include <filesystem>
#include <fstream>

#if defined(__linux__) && !defined(__SWITCH__)
#include <dlfcn.h>
#endif

#include <cstdlib>
#include <algorithm>
#include <thread>

#ifndef __SWITCH__
#include "ship/scripting/ScriptLoader.h"
#endif
#include "ship/resource/type/Json.h"
#include <fast/resource/ResourceType.h>
#include <ship/window/gui/Fonts.h>
#include <fast/resource/factory/DisplayListFactory.h>
#include <fast/resource/factory/TextureFactory.h>
#include <fast/resource/factory/MatrixFactory.h>
#include <fast/resource/factory/VertexFactory.h>
#include <fast/resource/factory/LightFactory.h>
#include <ship/resource/factory/BlobFactory.h>
#include <ship/resource/factory/JsonFactory.h>
#include <ship/utils/StringHelper.h>
#include <ship/resource/ResourceType.h>
#include <ship/window/gui/resource/Font.h>

#include "importer/AssetArrayFactory.h"
#include "importer/RawTextureFactory.h"
#include "importer/TextFactory.h"
#include "port/ui/Notification.h"
#include "port/importer/GenericArrayFactory.h"
#include "port/importer/ScriptFactory.h"
#include "controller/controldeck/ControlDeck.h"
#include "port/mods/utils/GfxPrint.h"
#include <ship/resource/archive/Archive.h>
#include "port/net/SatellaClient.h"
#include "port/ModList.h"
#include "port/romhack/Romhack.h"
#include "port/ModRules.h"
#include "port/features/Features.h"
#include "port/data/Saves.h"
#include "port/audio/ModSound.h"

#include <ship/log/Logger.h>
#include <ship/config/Config.h>
#include <ship/config/ConsoleVariable.h>
#include <ship/thread/ThreadPool.h>
#include <ship/debug/Console.h>
#include <ship/debug/CrashHandler.h>
#include <ship/events/Events.h>
#include <ship/window/FileDrop.h>
#include <ship/audio/Audio.h>
#ifdef __IOS__
#include <atomic>
#include <ship/audio/SDLAudioPlayer.h>
#endif
#include <fast/debug/GfxDebugger.h>
#ifdef ENABLE_SCRIPTING
#include <ship/security/Keystore.h>
#endif
#include <libultraship/bridge/consolevariablebridge.h>
#include <libultraship/bridge/resourcebridge.h>
#include <libultraship/bridge/windowbridge.h>
#include <libultraship/bridge/controllerbridge.h>
#include <libultraship/bridge/eventsbridge.h>
#include <libultraship/bridge/audiobridge.h>
#include <libultraship/bridge/crashhandlerbridge.h>
#include <libultraship/bridge/gfxdebuggerbridge.h>
#include <libultraship/bridge/gfxbridge.h>
#ifdef ENABLE_SCRIPTING
#include <libultraship/bridge/scriptingbridge.h>
#include <ship/scripting/ScriptLoader.h>
#include "port/api/api.h"
#include "port/api/ModOwner.hpp"
#endif

#ifdef __SWITCH__
#include <ship/port/switch/SwitchImpl.h>
#endif

const float imguiScaleOptionToValue[4] = { 0.75f, 1.0f, 1.5f, 2.0f };
std::shared_ptr<Fast::Fast3dWindow> gsFast3dWindow;
const uint32_t defaultImGuiScale = 1;
int32_t previousImGuiScaleIndex = -1;
float previousImGuiScale = defaultImGuiScale;
bool portArchiveVersionMatch = false;
std::string assets_path;

namespace {
struct GameplayViewport {
    float aspect;
    uint32_t nativeWidth;
    uint32_t nativeHeight;
};

#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
enum class GameplayViewportSource { Inactive, Missing, Bootstrap, Loader, Draw };

struct GameplayViewportSample {
    GameplayViewport viewport{};
    GameplayViewportSource source = GameplayViewportSource::Inactive;
    uint32_t push = 0;
    uint16_t slot = PhaseNoSlot;
};

// Publication, the game-facing readers, and capture run on the game/render thread.
const Fast::Fast3dWindow* sGameplayViewportWindow;
GameplayViewportSample sPublishedGameplayViewport;
GameplayViewportSample sTickGameplayViewport;
bool sGameplayAspectGetterRead;

GameplayViewport ReadGameplayViewport(const Fast::Interpreter& interpreter) {
    return { interpreter.mCurDimensions.aspect_ratio, interpreter.mNativeDimensions.width,
             interpreter.mNativeDimensions.height };
}

void PublishGameplayViewport(const Fast::Fast3dWindow& window, const Fast::Interpreter& interpreter,
                             GameplayViewportSource source, uint32_t push, uint16_t slot) {
    sGameplayViewportWindow = &window;
    sPublishedGameplayViewport = { ReadGameplayViewport(interpreter), source, push, slot };
}

bool HasTickGameplayViewport() {
    return sTickGameplayViewport.source >= GameplayViewportSource::Bootstrap;
}
#endif
} // namespace

#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
extern "C" void OwnedGameplayViewportBegin(void) {
    if (!UseOwnedGraphicsFrames()) {
        return;
    }

    sGameplayAspectGetterRead = false;
    auto* window = gsFast3dWindow.get();
    if (window && window == sGameplayViewportWindow) {
        sTickGameplayViewport = sPublishedGameplayViewport;
        return;
    }

    sTickGameplayViewport = { .source = GameplayViewportSource::Missing };
    if (window) {
        if (auto interpreter = window->GetInterpreterWeak().lock()) {
            // The loader can finish without rendering. Read the initialized
            // aspect as-is until the first StartFrame publication.
            sTickGameplayViewport = { ReadGameplayViewport(*interpreter), GameplayViewportSource::Bootstrap };
        }
    }
}

extern "C" void OwnedGameplayViewportEnd(void) {
    const auto source = sTickGameplayViewport.source;
    sTickGameplayViewport.source = GameplayViewportSource::Inactive;
    if (source == GameplayViewportSource::Inactive || !gPhaseWitnessEnabled ||
        (gPhaseWitnessPush > 2 && gPhaseWitnessPush % PhaseFlushPeriod != 0)) {
        return;
    }
    constexpr const char* sources[] = { "inactive", "missing", "bootstrap", "loader", "draw" };
    SPDLOG_WARN("Owned gameplay viewport push={} source={} source_push={} source_slot={} aspect_bits={:08x} getter_read={}",
                gPhaseWitnessPush, sources[static_cast<unsigned>(source)], sTickGameplayViewport.push,
                sTickGameplayViewport.slot, std::bit_cast<uint32_t>(sTickGameplayViewport.viewport.aspect),
                sGameplayAspectGetterRead);
}
#endif

namespace fs = std::filesystem;

extern "C" {
#include "sm64.h"
#include "audio/external.h"
#include "audio/internal.h"
#include "audio/load.h"
#include "game/ingame_menu.h"
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(ENABLE_SCRIPTING)
#include "game/area.h"
#include "level_table.h"
#endif
#include "variables.h"
bool prevAltAssets = false;
}

typedef struct {
    uint16_t major;
    uint16_t minor;
    uint16_t patch;
} OTRVersion;

GameEngine* GameEngine::Instance;

// Read the port version from an OTR file
OTRVersion ReadPortVersionFromOTR(std::string otrPath) {
    OTRVersion version = {};

    // Use a temporary archive instance to load the otr and read the version file
    auto archive = std::make_shared<Ship::O2rArchive>(otrPath);
    if (archive->Open()) {
        auto t = archive->LoadFile("portVersion");
        if (t != nullptr && t->IsLoaded) {
            auto stream = std::make_shared<Ship::MemoryStream>(t->Buffer->data(), t->Buffer->size());
            auto reader = std::make_shared<Ship::BinaryReader>(stream);
            reader->SetEndianness(Ship::Endianness::Big);
            version.major = reader->ReadUInt16();
            version.minor = reader->ReadUInt16();
            version.patch = reader->ReadUInt16();
        } else {
            SPDLOG_WARN("Failed to read portVersion file from O2R: {}", otrPath);
        }
    } else {
        SPDLOG_WARN("Failed to open O2R for version reading: {}", otrPath);
    }

    return version;
}

// Checks the program version stored in the otr and compares the major value to soh
// For Windows/Mac/Linux if the version doesn't match, offer to
OTRVersion DetectOTRVersion(std::string fileName) {
    bool isOtrOld = false;
    std::string otrPath = Ship::Context::LocateFileAcrossAppDirs(fileName);

    // Doesn't exist so nothing to do here
    if (!std::filesystem::exists(otrPath)) {
        SPDLOG_WARN("O2R file not found at path: {}", otrPath);
        return { INT16_MAX, INT16_MAX, INT16_MAX };
    }

    return ReadPortVersionFromOTR(otrPath);
}

bool VerifyArchiveVersion(OTRVersion version) {
    // Fork releases 3.0 through 3.3 use the upstream 3.0 game archive format.
    if (version.major == 3 && version.minor <= 3) {
        return true;
    }
    return version.major == gBuildVersionMajor && version.minor == gBuildVersionMinor;
}

// True when the archive's "version" file holds a ROM CRC we do not recognize in either byte
// order. A missing or unreadable file is not treated as unknown, so only a real mismatch
// sends the user back through extraction.
static bool IsArchiveGameVersionUnknown(const std::string& otrPath) {
    auto archive = std::make_shared<Ship::O2rArchive>(otrPath);
    if (!archive->Open()) {
        return false;
    }
    auto t = archive->LoadFile("version");
    if (t == nullptr || !t->IsLoaded || t->Buffer->size() < 5) {
        return false;
    }
    auto stream = std::make_shared<Ship::MemoryStream>(t->Buffer->data(), t->Buffer->size());
    auto reader = std::make_shared<Ship::BinaryReader>(stream);
    reader->SetEndianness(static_cast<Ship::Endianness>(reader->ReadUByte()));
    const uint32_t raw = reader->ReadUInt32();
    const uint32_t swapped = BSWAP32(raw);
    return raw != GAME_VERSION_US && raw != GAME_VERSION_JP && swapped != GAME_VERSION_US && swapped != GAME_VERSION_JP;
}

#ifdef __IOS__
namespace {
std::atomic_bool sIPadActive{ true };

int SDLCALL WatchIPadLifecycle(void*, SDL_Event* event) {
    switch (event->type) {
        case SDL_APP_WILLENTERBACKGROUND:
        case SDL_APP_DIDENTERBACKGROUND:
        case SDL_APP_TERMINATING:
            sIPadActive.store(false, std::memory_order_relaxed);
            break;
        case SDL_APP_DIDENTERFOREGROUND:
            sIPadActive.store(true, std::memory_order_relaxed);
            break;
    }
    return 1;
}
} // namespace

bool GameEngine::IsIPadActive() {
    return sIPadActive.load(std::memory_order_relaxed);
}

void GameEngine::SyncIPadAudioOutput() {
    // The game loop calls this between frames, after the audio worker has
    // completed any pending mix. Do not close a device from the SDL event watch.
    static bool suspended = false;
    const bool shouldSuspend = !IsIPadActive();
    if (shouldSuspend == suspended) {
        return;
    }
    suspended = shouldSuspend;
    auto audio = ShipCompat::GetAudio();
    if (auto player = std::dynamic_pointer_cast<Ship::SDLAudioPlayer>(audio->GetAudioPlayer())) {
        if (suspended) {
            player->SuspendOutput();
        } else {
            player->ResumeOutput();
        }
    }
}
#endif

GameEngine::GameEngine() : dictionary(nullptr) {
    this->context = Ship::Context::CreateInstance("Ghostship", "sm64");
    this->context->Init();
    ShipCompat::SetContext(this->context);

#ifdef __SWITCH__
    Ship::Switch::Init(Ship::PreInitPhase);
#endif

    auto logger =
        std::make_shared<Ship::Logger>("Ghostship", Ship::Context::GetPathRelativeToAppDirectory("logs/Ghostship.log"));
    context->GetChildren().Add(logger);
    logger->Init();
    LogFeed::Install();

    auto config =
        std::make_shared<Ship::Config>(Ship::Context::GetPathRelativeToAppDirectory("ghostship.cfg.json"), nullptr);
    context->GetChildren().Add(config);

    auto consoleVariables = std::make_shared<Ship::ConsoleVariable>(config);
    context->GetChildren().Add(consoleVariables);
    CVarSetConsoleVariable(consoleVariables);
#ifdef __IOS__
    // Register after loading saved settings and before Metal creates its framebuffers.
    CVarRegisterInteger(CVAR_SETTING("InterpolationFPS"), 60);
    CVarRegisterInteger(CVAR_MSAA_VALUE, 2);
    CVarRegisterInteger(CVAR_ENHANCEMENT("DisableLOD"), 1);
    CVarRegisterInteger(CVAR_ENHANCEMENT("DisableDrawDistance"), 1);
#endif
#if defined(__SWITCH__) || defined(__WIIU__) || defined(__WINRT__)
    CVarRegisterInteger(CVAR_IMGUI_CONTROLLER_NAV, 1); // always enable controller nav on consoles
#endif

    gsFast3dWindow = std::make_shared<Fast::Fast3dWindow>(std::vector<std::shared_ptr<Ship::GuiWindow>>({}), config,
                                                          consoleVariables);

#if (_DEBUG)
    auto defaultLogLevel = spdlog::level::debug;
#else
    auto defaultLogLevel = spdlog::level::info;
#endif
    auto logLevel =
        static_cast<spdlog::level::level_enum>(CVarGetInteger(CVAR_DEVELOPER_TOOLS("LogLevel"), defaultLogLevel));
    spdlog::set_level(logLevel);
    spdlog::flush_on(logLevel);

    assets_path = Ship::Context::LocateFileAcrossAppDirs("ghostship.o2r");
    portArchiveVersionMatch = std::filesystem::exists(assets_path);

    auto threadPool =
        std::make_shared<Ship::ThreadPool>(std::max(1, (int32_t)(std::thread::hardware_concurrency() - 3 - 1)));
    context->GetChildren().Add(threadPool);

#ifdef ENABLE_SCRIPTING
    auto keystore = std::make_shared<Ship::Keystore>(config);
    context->GetChildren().Add(keystore);
    auto resourceManager = std::make_shared<Ship::ResourceManager>(threadPool, keystore);
#else
    auto resourceManager = std::make_shared<Ship::ResourceManager>(threadPool);
#endif
    context->GetChildren().Add(resourceManager);
    ResourceSetResourceManager(resourceManager);

    auto controlDeck = std::make_shared<LUS::ControlDeck>(gsFast3dWindow, consoleVariables);
    context->GetChildren().Add(controlDeck);
    ControllerSetControlDeck(controlDeck);

    try {
        nlohmann::json rmArgs;
        rmArgs["archivePaths"] = std::vector<std::string>{ assets_path };
        rmArgs["validHashes"] = std::vector<uint32_t>{};
        resourceManager->Init(rmArgs);
    } catch (const std::exception& e) { SPDLOG_WARN("ResourceManager init deferred: {}", e.what()); }

    auto console = std::make_shared<Ship::Console>();
    context->GetChildren().Add(console);
    console->Init();

#ifdef ENABLE_SCRIPTING
    resourceManager->GetArchiveManager()->SetUntrustedArchiveHandler(
        [](Ship::Archive& archive, Ship::KeystoreEntry& key) {
            const auto info = archive.GetManifest();

            std::string message = "An archive from an unknown author was detected.\n\n";
            message += "Mod Name: " + info.Name + "\n";
            message += "Author: " + info.Author + "\n\n";
            message += "Do you want to trust this author and load the mod?";

            constexpr SDL_MessageBoxButtonData buttons[] = {
                { SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Yes" },
                { SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "No" },
            };

            const SDL_MessageBoxColorScheme colorScheme = { {
                /* [SDL_MESSAGEBOX_COLOR_BACKGROUND] */
                { 35, 35, 35 }, // Dark Grey
                /* [SDL_MESSAGEBOX_COLOR_TEXT] */
                { 240, 240, 240 }, // Off-White
                /* [SDL_MESSAGEBOX_COLOR_BUTTON_BORDER] */
                { 255, 100, 100 }, // Warning Red/Orange
                /* [SDL_MESSAGEBOX_COLOR_BUTTON_BACKGROUND] */
                { 60, 60, 60 }, // Lighter Grey
                /* [SDL_MESSAGEBOX_COLOR_BUTTON_SELECTED] */
                { 200, 60, 60 } // Dark Red/Orange when hovered/selected
            } };

            const SDL_MessageBoxData messageboxdata = { SDL_MESSAGEBOX_WARNING,
                                                        nullptr,
                                                        "Security Warning: Untrusted Author",
                                                        message.c_str(),
                                                        SDL_arraysize(buttons),
                                                        buttons,
                                                        &colorScheme };

            int buttonid;
            if (SDL_ShowMessageBox(&messageboxdata, &buttonid) < 0) {
                return false;
            }

            return buttonid == 1;
        });
#endif

    auto crashHandler = std::make_shared<Ship::CrashHandler>();
    context->GetChildren().Add(crashHandler);
    CrashHandlerSetComponent(crashHandler);

    context->GetChildren().Add(gsFast3dWindow);
    WindowSetWindowComponent(gsFast3dWindow);
    GfxSetFast3dWindow(gsFast3dWindow);

    auto gfxDebugger = std::make_shared<Fast::GfxDebugger>();
    context->GetChildren().Add(gfxDebugger);
    GfxDebuggerSetComponent(gfxDebugger);

    gsFast3dWindow->Init();
#ifdef __IOS__
    SDL_AddEventWatch(WatchIPadLifecycle, nullptr);
#endif

    auto events = std::make_shared<Ship::Events>();
    context->GetChildren().Add(events);
    EventSystemSetEvents(events);

    GhostshipGui::SetupMenu();

    if (portArchiveVersionMatch) {
        fontMono = CreateFontWithSize(16.0f, "fonts/Inconsolata-Regular.ttf");
        fontMonoLarger = CreateFontWithSize(20.0f, "fonts/Inconsolata-Regular.ttf");
        fontMonoLargest = CreateFontWithSize(24.0f, "fonts/Inconsolata-Regular.ttf");
        fontStandard = CreateFontWithSize(16.0f, "fonts/Montserrat-Regular.ttf");
        fontStandardLarger = CreateFontWithSize(20.0f, "fonts/Montserrat-Regular.ttf");
        fontStandardLargest = CreateFontWithSize(24.0f, "fonts/Montserrat-Regular.ttf");
        ImGui::GetIO().FontDefault = fontStandardLarger;
    }

    previousImGuiScaleIndex = -1;
    previousImGuiScale = defaultImGuiScale;
    ScaleImGui();
}

typedef enum ExtractSteps {
    ES_PORT_ARCHIVE,
    ES_WINDOWS,
    ES_EXTRACT_ARGS,
    ES_EXTRACT,
    ES_VERIFY,
    GS_COMPILE,
    GS_LOAD,
    GS_LOADING,
    GS_WAIT
} ExtractSteps;

// Set when the saved ROM archive exists but cannot be opened (see LoadResourceFiles).
static bool sRomArchiveFailed = false;

typedef enum PromptSteps {
    PS_FILE_CHECK,
    PS_LOCAL,
    PS_FIRST,
    PS_DUPE,
    PS_WAIT,
    PS_NONE,
    PS_WEB_CHOICE,
    PS_WEB_UPLOAD,
} PromptSteps;

typedef enum WindowsSteps {
    WS_TEMP,
    WS_PERMS,
    WS_ONEDRIVE,
    WS_DONE,
} WindowsSteps;

bool IsSubpath(const std::filesystem::path& path, const std::filesystem::path& base) {
    auto rel = std::filesystem::relative(path, base);
    return !rel.empty() && rel.native()[0] != '.';
}

bool PathTestCleanup(FILE* tfile) {
    try {
        if (std::filesystem::exists("./text.txt"))
            std::filesystem::remove("./text.txt");
        if (std::filesystem::exists("./test/"))
            std::filesystem::remove("./test/");
    } catch (std::filesystem::filesystem_error const& ex) { return false; }
    return true;
}

void CheckAndCreateModFolder() {
    try {
        std::string modsPath = Ship::Context::LocateFileAcrossAppDirs("mods", "sm64");
        if (!std::filesystem::exists(modsPath)) {
            // Create mods folder relative to app dir
            modsPath = Ship::Context::GetPathRelativeToAppDirectory("mods", "sm64");
            std::string filePath = modsPath + "/custom_mod_files_go_here.txt";
            if (std::filesystem::create_directories(modsPath)) {
                std::ofstream(filePath).close();
            }
        }
    } catch (std::filesystem::filesystem_error const& ex) {
        // Couldn't make the folder, continue silently
        return;
    }
}

static void SetupScriptLoader(std::shared_ptr<Ship::Context> context) {
#ifndef ENABLE_SCRIPTING
    return;
#else
    if (ShipCompat::GetScriptLoader() != nullptr) {
        return;
    }
    std::unordered_map<std::string, std::string> defines = {
        { "VERSION_US", "1" }, { "ENABLE_RUMBLE", "1" }, { "F3D_OLD", "1" },           { "F3D_GBI", "1" },
        { "GBI_FLOATS", "1" }, { "_LANGUAGE_C", "1" },   { "_USE_MATH_DEFINES", "1" }, { "AVOID_UB", "1" },
    };

#ifdef _WIN32
    const std::string tccBase = Ship::Context::GetAppBundlePath() + "/.tcc";
    const std::vector<std::string> includePaths = {
        tccBase + "/include",     tccBase + "/include/tcc",     tccBase + "/include/winapi",
        tccBase + "/include/sys", tccBase + "/include/sec_api",
    };
    const std::vector<std::string> libraryPaths = { tccBase + "/lib" };
    const std::string buildOptions = "-g -rdynamic";
    const std::vector<std::string> libraries = { "Ghostship" };
#else
    std::string tccBase = Ship::Context::GetPathRelativeToAppDirectory(".tcc");
    if (!std::filesystem::exists(tccBase)) {
        tccBase = Ship::Context::GetAppBundlePath() + "/.tcc";
    }

    std::vector<std::string> includePaths = { tccBase + "/include" };

#ifdef __APPLE__
    {
        FILE* fp = popen("xcrun --show-sdk-path 2>/dev/null", "r");
        if (fp) {
            char buf[4096] = {};
            if (fgets(buf, sizeof(buf), fp)) {
                std::string sdkPath(buf);
                sdkPath.erase(sdkPath.find_last_not_of("\n\r \t") + 1);
                if (!sdkPath.empty()) {
                    includePaths.push_back(sdkPath + "/usr/include");
                }
            }
            pclose(fp);
        }
    }
#endif

#if defined(__linux__) && !defined(__ANDROID__)
    // On systems without libc6-dev (AppImage targets), libc.so doesn't exist — only
    // libc.so.6 does. TCC needs libc.so to link mods. Create a symlink in .tcc/lib/
    // pointing to the real libc that's already loaded in the running process.
    {
        auto libcStub = std::filesystem::path(tccBase) / "lib" / "libc.so";
        std::error_code ec;
        bool isStale = std::filesystem::is_symlink(libcStub) && !std::filesystem::exists(libcStub, ec);
        if (!std::filesystem::exists(libcStub) || isStale) {
            Dl_info info = {};
            void* libcFunc = dlsym(RTLD_DEFAULT, "printf");
            if (libcFunc && dladdr(libcFunc, &info) && info.dli_fname && *info.dli_fname) {
                std::filesystem::remove(libcStub, ec);
                std::filesystem::create_symlink(info.dli_fname, libcStub, ec);
                if (ec) {
                    SPDLOG_WARN("ScriptLoader: failed to create libc.so symlink: {}", ec.message());
                }
            }
        }
    }
#endif

    std::vector<std::string> libraryPaths = { tccBase + "/lib" };
#ifdef __ANDROID__
    defines["__ANDROID_MIN_SDK_VERSION__"] = std::to_string(__ANDROID_MIN_SDK_VERSION__);
    defines["__ANDROID_API__"] = std::to_string(__ANDROID_API__);
    Dl_info self = {};
    if (dladdr((void*)&SetupScriptLoader, &self) && self.dli_fname != nullptr) {
        libraryPaths.push_back(std::filesystem::path(self.dli_fname).parent_path().string());
    }
    const std::string buildOptions = "-nostdlib";
    const std::vector<std::string> libraries = { "tcc1", "main" };
#else
    const std::string buildOptions = "-g -rdynamic";
    const std::vector<std::string> libraries = {};
#endif
#endif

    auto scriptLoader = std::make_shared<Ship::ScriptLoader>(defines, GS_CODE_VERSION, buildOptions, includePaths,
                                                             libraryPaths, libraries, ShipCompat::GetResourceManager());
    scriptLoader->SetApiVersion(GS_API_VERSION);
    scriptLoader->SetEntryHook(
        [](const std::string& name, const std::string& symbol, Ship::Scripting::LibraryFunc_t entry) {
            if (entry != nullptr) {
                ModOwner::Scope scope(name);
                entry();
            }
            if (symbol == "ModExit") {
                ModOwner::Release(name);
            }
        });
    context->GetChildren().Add(scriptLoader);
    ScriptSetLoader(scriptLoader);
#endif
}

void GameEngine::LoadResourceFiles() {
    SetupScriptLoader(context);

    std::string romPath = Ship::Context::LocateFileAcrossAppDirs("sm64.o2r", "sm64");
    if (std::filesystem::exists(romPath)) {
        sRomArchiveFailed = ShipCompat::GetResourceManager()->GetArchiveManager()->AddArchive(romPath) == nullptr;
    }

    // The selected romhack shadows the base game; the mods mounted next shadow both.
    Romhack::Mount(ShipCompat::GetResourceManager()->GetArchiveManager());

    const std::string patches_path = Ship::Context::GetPathRelativeToAppDirectory("mods");

    if (!patches_path.empty()) {
        if (!std::filesystem::exists(patches_path)) {
            std::filesystem::create_directories(patches_path);
        }

        if (std::filesystem::is_directory(patches_path)) {
            for (auto it = std::filesystem::recursive_directory_iterator(patches_path);
                 it != std::filesystem::recursive_directory_iterator(); ++it) {
                const auto& p = *it;
                // Folders starting with ~ (mods/~romhacks) are managed by the port, not mounted as mods.
                if (p.is_directory() && p.path().filename().string().starts_with("~")) {
                    it.disable_recursion_pending();
                    continue;
                }
                const auto ext = p.path().extension().string();
                if (StringHelper::IEquals(ext, ".otr") || StringHelper::IEquals(ext, ".o2r")) {
                    ShipCompat::GetResourceManager()->GetArchiveManager()->AddArchive(p.path().generic_string());
                }

                if (StringHelper::IEquals(ext, ".zip")) {
                    SPDLOG_WARN("Zip files should be only used for development purposes, not for distribution");
                    ShipCompat::GetResourceManager()->GetArchiveManager()->AddArchive(p.path().generic_string());
                }
            }

            for (const auto& p : std::filesystem::directory_iterator(patches_path)) {
                if (p.is_directory() && !p.path().filename().string().starts_with("~")) {
                    SPDLOG_INFO("Found mod directory: {}", p.path().generic_string());
                    ShipCompat::GetResourceManager()->GetArchiveManager()->AddArchive(p.path().generic_string());
                }
            }
        }
    }

    ModList::Apply();
    // The romhack and the mounted mods are known now; their rules apply before ShipInit reads any feature.
    ModRules::Resolve();

#ifdef ENABLE_SCRIPTING
    auto archive = ShipCompat::GetResourceManager()->GetArchiveManager();
    auto list = archive->GetArchives();

    for (const auto& entry : *list) {
        const auto& info = entry->GetManifest();
        if (info.Main.empty()) {
            continue;
        }

        this->totalScripts++;
    }
#endif // ENABLE_SCRIPTING
}

#ifdef ENABLE_SCRIPTING
static std::vector<std::pair<std::string, std::string>>
CompileScripts(const std::function<void(const std::string&)>& onStart, const std::function<void()>& onFinish) {
    std::vector<std::pair<std::string, std::string>> errors;
    auto scripts = ShipCompat::GetScriptLoader();
    if (scripts == nullptr) {
        return errors;
    }
    ModList::ClearStatus();
    const auto archives = ShipCompat::GetResourceManager()->GetArchiveManager()->GetArchives();
    for (const auto& archive : *archives) {
        const auto& info = archive->GetManifest();
        if (info.Main.empty() && info.Binaries.empty()) {
            continue;
        }
        if (onStart) {
            onStart(info.Name);
        }
        try {
            scripts->Compile(archive);
        } catch (const std::exception& e) {
            SPDLOG_ERROR("Failed to build {}: {}", info.Name, e.what());
            errors.emplace_back(info.Name, e.what());
            ModList::SetStatus(info.Name, std::string("Failed to build: ") + e.what(), true);
        }
        if (onFinish) {
            onFinish();
        }
    }
    return errors;
}

static void ReportLoad(const std::shared_ptr<Ship::ScriptLoader>& scripts) {
    for (const auto& error : scripts->GetLoadErrors()) {
        for (auto& entry : ModList::Entries()) {
            const std::string& name = entry.archive->GetManifest().Name;
            if (error.rfind(name + ": ", 0) == 0) {
                entry.status = "Skipped: " + error.substr(name.size() + 2);
                entry.failed = true;
            }
        }
    }
    for (auto& entry : ModList::Entries()) {
        if (entry.enabled && entry.status.empty()) {
            entry.status = "Loaded";
        }
    }
    for (const auto& error : scripts->GetLoadErrors()) {
        Notification::Emit({ .message = "Skipped " + error,
                             .messageColor = ImVec4(1.0f, 0.5f, 0.5f, 1.0f),
                             .remainingTime = 8.0f,
                             .mute = true });
    }
}
#endif

#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(ENABLE_SCRIPTING)
namespace {
enum class StarPrefetchRoute { Idle, Selector, Transit, Course, Retired };
StarPrefetchRoute sStarPrefetchRoute = StarPrefetchRoute::Idle;
StarPrefetchRoute sBobIngressRoute = StarPrefetchRoute::Idle;

void RetireBobIngressTexturePrefetch() {
    if (sBobIngressRoute != StarPrefetchRoute::Idle && sBobIngressRoute != StarPrefetchRoute::Retired) {
        sBobIngressRoute = StarPrefetchRoute::Retired;
        ShipCompat::GetResourceManager()->RetireBobIngressTexturePrefetch();
    }
}

void RetireStarTexturePrefetch(const char* reason) {
    if (sStarPrefetchRoute == StarPrefetchRoute::Idle || sStarPrefetchRoute == StarPrefetchRoute::Retired) {
        return;
    }
    sStarPrefetchRoute = StarPrefetchRoute::Retired;
    ShipCompat::GetResourceManager()->CancelActSelectTexturePrefetch(reason);
}

bool sCcmTexturePrefetchEnabled = false;
bool sCcmDoorReadinessEnabled = false;
bool sCcmBobombReadinessEnabled = false;

void SeedSharedHdTextures(Fast::Interpreter& interpreter) {
    auto* renderer = interpreter.GetCurrentRenderingAPI();
    if (std::string_view(renderer->GetName()) != "deko3d" ||
        !CVarGetInteger("gDeveloperTools.ExperimentalPreparedTextures", 0)) {
        return;
    }
    const auto manager = ShipCompat::GetResourceManager();
    if (!manager->IsAltAssetsEnabled()) {
        return;
    }

    // Acquire immutable resources while startup owns the archive mapping.
    constexpr const char* paths[] = {
        "alt/actors/star/star_surface",
        "alt/textures/outside/castle_grounds_textures.0B000",
        "alt/actors/king_bobomb/king_bob-omb_crown_rim",
    };
    const bool batch = CVarGetInteger("gDeveloperTools.ExperimentalPreparedTextureBatch", 0);
    auto* deko3d = static_cast<Fast::GfxRenderingAPIDeko3d*>(renderer);
    for (auto path : paths) {
        if ((!batch && path != paths[0]) || !manager->GetArchiveManager()->HasFile(path)) {
            continue;
        }
        const auto start = std::chrono::steady_clock::now();
        auto texture = std::dynamic_pointer_cast<Fast::Texture>(manager->LoadResource(path, /*loadExact=*/true));
        const bool queued = deko3d->QueuePreparedTexture(std::move(texture), path != paths[0]);
        const double elapsed = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start).count();
        SPDLOG_INFO("Prepared HD startup request: queued={}, archive acquisition {:.1f} ms ({})", queued, elapsed, path);
    }
}

void PrepareCcmTexturePrefetch() {
    auto* marker = std::fopen("./ccm-warp-texture-prefetch.on", "rb");
    if (!marker) {
        return;
    }
    std::fclose(marker);
    sCcmTexturePrefetchEnabled = true;
    if (auto* doorMarker = std::fopen("./ccm-door-ready-retention.on", "rb")) {
        std::fclose(doorMarker);
        sCcmDoorReadinessEnabled = true;
    }
    if (auto* bobombMarker = std::fopen("./ccm-bobomb-ready-retention.on", "rb")) {
        std::fclose(bobombMarker);
        sCcmBobombReadinessEnabled = true;
    }
    static constexpr Ship::ResourceManager::RawPrefetchEntry entries[] = {
#include "CcmTexturePrefetchEntries.inc"
    };
    ShipCompat::GetResourceManager()->PrepareCcmTexturePrefetch(entries, sCcmDoorReadinessEnabled,
                                                               sCcmBobombReadinessEnabled);
}

void OnCcmTexturePrefetchDestination(int16_t level, int16_t area, const char* route) {
    if (!sCcmTexturePrefetchEnabled) {
        return;
    }
    auto manager = ShipCompat::GetResourceManager();
    if (level == LEVEL_CCM && area == 1) {
        // A real same-area warp can replace the route without unloading the area.
        if (sCcmDoorReadinessEnabled || sCcmBobombReadinessEnabled) {
            manager->CloseCcmTextureReadiness("redirect");
        }
        // Use the effective rate that drives ProcessGfxCommands' 30 Hz originals.
        if (GameEngine::GetInterpolationFPS() == 60) {
            manager->StartCcmTexturePrefetch(route);
        }
    } else {
        manager->ExpireCcmTexturePrefetch("redirect");
    }
}
} // namespace

extern "C" void StarTexturePrefetchOnActSelect(int16_t level) {
    if (sStarPrefetchRoute != StarPrefetchRoute::Idle || level != LEVEL_BOB ||
        CVarGetInteger("gEnhancements.Graphics.AsyncTextureLoad", 0)) {
        return;
    }
    const auto interpreter = gsFast3dWindow ? gsFast3dWindow->GetInterpreterWeak().lock() : nullptr;
    auto* renderer = interpreter ? interpreter->GetCurrentRenderingAPI() : nullptr;
    if (!renderer || std::string_view(renderer->GetName()) != "deko3d") {
        return;
    }
    if (sBobIngressRoute == StarPrefetchRoute::Idle) {
        if (auto* marker = std::fopen("./bob-ingress-texture-prefetch.on", "rb")) {
            std::fclose(marker);
            static constexpr Ship::ResourceManager::RawPrefetchEntry ingressEntries[] = {
#include "BobIngressTextureEntries.inc"
            };
            if (ShipCompat::GetResourceManager()->StartBobIngressTexturePrefetch(ingressEntries)) {
                sBobIngressRoute = StarPrefetchRoute::Selector;
            }
        }
    }
    static constexpr Ship::ResourceManager::RawPrefetchEntry entries[] = {
        {"alt/actors/sparkle/sparkle_5", 349284, 0x5557bfb5},
        {"alt/actors/sparkle/sparkle_4", 349284, 0x4ef8e457},
        {"alt/actors/sparkle/sparkle_3", 349284, 0xf8c49a64},
        {"alt/actors/sparkle/sparkle_2", 349284, 0x01065bd2},
        {"alt/actors/sparkle/sparkle_1", 349284, 0xda77bb38},
        {"alt/actors/sparkle/sparkle_0", 349284, 0x4befb5c4},
    };
    if (ShipCompat::GetResourceManager()->StartActSelectTexturePrefetch(entries)) {
        sStarPrefetchRoute = StarPrefetchRoute::Selector;
    }
}

extern "C" void StarTexturePrefetchOnActConfirmed(int16_t level) {
    if (sBobIngressRoute == StarPrefetchRoute::Selector && level == LEVEL_BOB) {
        sBobIngressRoute = StarPrefetchRoute::Transit;
    }
    if (sStarPrefetchRoute == StarPrefetchRoute::Selector && level == LEVEL_BOB) {
        sStarPrefetchRoute = StarPrefetchRoute::Transit;
    }
}

extern "C" void StarTexturePrefetchOnCourseEntered(int16_t level, int16_t area) {
    if (sBobIngressRoute == StarPrefetchRoute::Transit && level == LEVEL_BOB && area == 1) {
        sBobIngressRoute = StarPrefetchRoute::Course;
        ShipCompat::GetResourceManager()->OpenBobIngressTextureDemand();
    } else {
        RetireBobIngressTexturePrefetch();
    }
    if (sStarPrefetchRoute == StarPrefetchRoute::Transit && level == LEVEL_BOB && area == 1) {
        sStarPrefetchRoute = StarPrefetchRoute::Course;
        ShipCompat::GetResourceManager()->OpenActSelectTextureDemand();
    } else {
        RetireStarTexturePrefetch("course_changed");
    }
}

extern "C" void StarTexturePrefetchOnReset() {
    RetireStarTexturePrefetch("reset_or_special_warp");
    RetireBobIngressTexturePrefetch();
}

extern "C" void CcmTexturePrefetchOnWarp(int16_t level, int16_t area) {
    RetireStarTexturePrefetch("warp");
    RetireBobIngressTexturePrefetch();
    OnCcmTexturePrefetchDestination(level, area, "warp");
}

extern "C" void CcmTexturePrefetchOnAreaExit() {
    // The confirmed act selector clears its own area before course entry.
    if (sBobIngressRoute != StarPrefetchRoute::Transit) {
        RetireBobIngressTexturePrefetch();
    }
    if (sStarPrefetchRoute != StarPrefetchRoute::Transit) {
        RetireStarTexturePrefetch("area_exit");
    }
    if (sCcmDoorReadinessEnabled || sCcmBobombReadinessEnabled) {
        ShipCompat::GetResourceManager()->CloseCcmTextureReadiness("area_exit");
    }
}

extern "C" void CcmTexturePrefetchOnSelector(int16_t level) {
    // The selector confirms the level, then the stock default spawn is
    // selected by its native intro route.
    RetireStarTexturePrefetch("debug_selector");
    RetireBobIngressTexturePrefetch();
    OnCcmTexturePrefetchDestination(level, 1, "selector");
}
#endif

#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
extern "C" void CcmTickMotionLogEvent(const char* event, const char* reason, uint32_t count, uint32_t push) {
    SPDLOG_INFO("CCM tick motion {} count={} push={} reason={}", event, count, push, reason ? reason : "none");
}

extern "C" void CcmTickMotionLogState(const CcmTickMotionReceipt* row) {
    SPDLOG_INFO("CCM tick motion state kind={} tick={} push={} timer={} area_before={} area_after={} rng={} "
                "buttons={:04x} lx={} ly=0 rx={} ry=0 down={:04x} pressed={:04x} "
                "action={:08x} action_state={} action_timer={} face_yaw={} camera_mode={} camera_yaw={} camera_roll={} "
                "mario={:08x},{:08x},{:08x} velocity={:08x},{:08x},{:08x} "
                "camera={:08x},{:08x},{:08x} focus={:08x},{:08x},{:08x}",
                row->kind, row->tick, row->push, row->timer, row->areaBefore, row->areaAfter, row->rng,
                row->buttons, row->lx, row->rx, row->down, row->pressed, row->action, row->actionState, row->actionTimer,
                row->faceYaw, row->cameraMode, row->cameraYaw, row->cameraRoll,
                row->marioPos[0], row->marioPos[1], row->marioPos[2], row->marioVel[0], row->marioVel[1],
                row->marioVel[2], row->cameraPos[0], row->cameraPos[1], row->cameraPos[2], row->cameraFocus[0],
                row->cameraFocus[1], row->cameraFocus[2]);
}
#endif

static bool HasStockFortressWalls() {
    // Texture packs can keep the wall cue. A mod replacing any part of the
    // wall mesh, its lights or its drawing commands owns the entire effect.
    const auto wallArchives = ShipCompat::GetResourceManager()->GetArchiveManager()->GetArchives();
    const auto gamePath = Ship::Context::LocateFileAcrossAppDirs("sm64.o2r", "sm64");
    bool stockWalls = false;
    for (const auto& archive : *wallArchives) {
        const bool game = archive->GetPath() == gamePath;
        stockWalls |= game;
        for (const char* part : { "vertex_0700F0A0", "vertex_0700F0D0", "vertex_0700F238", "vertex_0700F268",
                                  "lights_0700F088", "lights_0700F220", "dl_0700F130", "dl_0700F170", "dl_0700F1A8",
                                  "dl_0700F2C8", "dl_0700F308", "dl_0700F340" }) {
            const std::string path = std::string("levels/wf/wf_seg7_") + part;
            if (archive->HasFile(path) != game || archive->HasFile("alt/" + path)) {
                return false;
            }
        }
    }
    return stockWalls;
}

void GameEngine::FinishInit() {
    spdlog::set_pattern("[%H:%M:%S.%e] [%s:%#] [%l] %v");
    SPDLOG_INFO("Starting Ghostship version {} (Branch: {} | Commit: {})", (char*)gBuildVersion, (char*)gGitBranch,
                (char*)gGitCommitHash);

    auto fileDropMgr = std::make_shared<Ship::FileDrop>(gsFast3dWindow);
    context->GetChildren().Add(fileDropMgr);
    fileDropMgr->Init();

    SetupScriptLoader(context);

    auto audio = std::make_shared<Ship::Audio>(
        Ship::AudioSettings{ .SampleRate = 32000, .SampleLength = 512, .DesiredBuffered = 1100 },
        ShipCompat::GetConfig());
    context->GetChildren().Add(audio);
    AudioSetAudioComponent(audio);
#ifdef __IOS__
    // Use the same playback audio session as the working iPad builds. The
    // lifecycle handler releases the audio device when the app backgrounds.
    // An earlier failure to open audio could have saved the Null backend.
    auto config = ShipCompat::GetConfig();
    auto settings = ShipCompat::GetConsoleVariables();
    constexpr auto audioRecoveryVersion = "gSettings.IPadAudioRecoveryVersion";
    if (settings->GetInteger(audioRecoveryVersion, 0) < 1 && config->GetString("Window.AudioBackend") == "null") {
        config->SetString("Window.AudioBackend", "sdl");
    }
#endif
    audio->Init();
#ifdef __IOS__
    if (audio->GetCurrentAudioBackend() == Ship::AudioBackend::SDL) {
        settings->SetInteger(audioRecoveryVersion, 1);
        settings->Save();
    }
#endif
#ifdef __SWITCH__
    Ship::Switch::Init(Ship::PostInitPhase);
#endif

    gsFast3dWindow->SetTargetFps(60);
    gsFast3dWindow->SetMaximumFrameLatency(1);
    gsFast3dWindow->SetRendererUCode(ucode_f3d);

#if defined(__EMSCRIPTEN__) || defined(GHOSTSHIP_SWITCH_DEKO3D)
    CVarRegisterInteger(CVAR_SETTING("InterpolationFPS"), 60);
#endif

    auto loader = ShipCompat::GetResourceManager()->GetResourceLoader();
    auto blobFactory = std::make_shared<Ship::ResourceFactoryBinaryBlobV0>();

    loader->RegisterResourceFactory(std::make_shared<SM64::AnimationFactoryV0>(), RESOURCE_FORMAT_BINARY, "Animation",
                                    static_cast<uint32_t>(SM64::ResourceType::Anim), 0);
    loader->RegisterResourceFactory(std::make_shared<SM64::AudioBankFactoryV0>(), RESOURCE_FORMAT_BINARY, "AudioBank",
                                    static_cast<uint32_t>(SM64::ResourceType::Bank), 0);
    loader->RegisterResourceFactory(std::make_shared<SM64::AudioSampleFactoryV0>(), RESOURCE_FORMAT_BINARY,
                                    "AudioSample", static_cast<uint32_t>(SM64::ResourceType::Sample), 0);
    loader->RegisterResourceFactory(std::make_shared<SM64::AudioSampleXMLFactoryV0>(), RESOURCE_FORMAT_XML,
                                    "AudioSample", static_cast<uint32_t>(SM64::ResourceType::Sample), 0);
    loader->RegisterResourceFactory(std::make_shared<SM64::AudioSequenceFactoryV0>(), RESOURCE_FORMAT_BINARY,
                                    "AudioSequence", static_cast<uint32_t>(SM64::ResourceType::Sequence), 0);
    loader->RegisterResourceFactory(std::make_shared<SM64::AudioSequenceXMLFactoryV0>(), RESOURCE_FORMAT_XML,
                                    "Sequence", static_cast<uint32_t>(SM64::ResourceType::Sequence), 0);
    loader->RegisterResourceFactory(std::make_shared<SM64::DialogFactoryV0>(), RESOURCE_FORMAT_BINARY, "Dialog",
                                    static_cast<uint32_t>(SM64::ResourceType::SDialog), 0);
    loader->RegisterResourceFactory(std::make_shared<SM64::DictionaryFactoryV0>(), RESOURCE_FORMAT_BINARY, "Dictionary",
                                    static_cast<uint32_t>(SM64::ResourceType::Dictionary), 0);
    loader->RegisterResourceFactory(std::make_shared<Fast::ResourceFactoryBinaryTextureV0>(), RESOURCE_FORMAT_BINARY,
                                    "Texture", static_cast<uint32_t>(Fast::ResourceType::Texture), 0);
    loader->RegisterResourceFactory(std::make_shared<Fast::ResourceFactoryBinaryTextureV1>(), RESOURCE_FORMAT_BINARY,
                                    "Texture", static_cast<uint32_t>(Fast::ResourceType::Texture), 1);
    loader->RegisterResourceFactory(std::make_shared<MK64::ResourceFactoryBinaryRawTextureV0>(), RESOURCE_FORMAT_BINARY,
                                    "RawTexture", static_cast<uint32_t>(SM64::ResourceType::RawTexture), 0);
    loader->RegisterResourceFactory(std::make_shared<MK64::ResourceFactoryBinaryRawTextureV1>(), RESOURCE_FORMAT_BINARY,
                                    "RawTexture", static_cast<uint32_t>(SM64::ResourceType::RawTexture), 1);
    loader->RegisterResourceFactory(std::make_shared<SM64::VertexFactoryV0>(), RESOURCE_FORMAT_BINARY,
                                    "Vertex", static_cast<uint32_t>(Fast::ResourceType::Vertex), 0);
    loader->RegisterResourceFactory(std::make_shared<Fast::ResourceFactoryXMLVertexV0>(), RESOURCE_FORMAT_XML, "Vertex",
                                    static_cast<uint32_t>(Fast::ResourceType::Vertex), 0);
    loader->RegisterResourceFactory(std::make_shared<SM64::WallDisplayListFactory>(HasStockFortressWalls()),
                                    RESOURCE_FORMAT_BINARY, "DisplayList",
                                    static_cast<uint32_t>(Fast::ResourceType::DisplayList), 0);
    loader->RegisterResourceFactory(std::make_shared<Fast::ResourceFactoryXMLDisplayListV0>(), RESOURCE_FORMAT_XML,
                                    "DisplayList", static_cast<uint32_t>(Fast::ResourceType::DisplayList), 0);
    loader->RegisterResourceFactory(std::make_shared<Fast::ResourceFactoryBinaryMatrixV0>(), RESOURCE_FORMAT_BINARY,
                                    "Matrix", static_cast<uint32_t>(Fast::ResourceType::Matrix), 0);
    loader->RegisterResourceFactory(std::make_shared<Fast::ResourceFactoryBinaryLightV0>(), RESOURCE_FORMAT_BINARY,
                                    "Light", static_cast<uint32_t>(Fast::ResourceType::Light), 0);
    loader->RegisterResourceFactory(std::make_shared<SM64::ResourceFactoryBinaryAssetArrayV0>(), RESOURCE_FORMAT_BINARY,
                                    "AssetArray", static_cast<uint32_t>(SM64::ResourceType::AssetArray), 0);
    loader->RegisterResourceFactory(std::make_shared<SM64::TrajectoryFactoryV0>(), RESOURCE_FORMAT_BINARY, "Trajectory",
                                    static_cast<uint32_t>(SM64::ResourceType::Trajectory), 0);
    loader->RegisterResourceFactory(std::make_shared<SM64::MovtexFactoryV0>(), RESOURCE_FORMAT_BINARY, "Movtex",
                                    static_cast<uint32_t>(SM64::ResourceType::Movtex), 0);
    // TODO: This shit needs to change, i mean why i have 5 factories doing the same thing xD
    loader->RegisterResourceFactory(std::make_shared<SF64::ResourceFactoryBinaryGenericArrayV0>(),
                                    RESOURCE_FORMAT_BINARY, "GenericArray",
                                    static_cast<uint32_t>(SM64::ResourceType::GenericArray), 0);
    loader->RegisterResourceFactory(std::make_shared<SM64::MovtexFactoryV0>(), RESOURCE_FORMAT_BINARY, "Collision",
                                    static_cast<uint32_t>(SM64::ResourceType::Collision), 0);
    loader->RegisterResourceFactory(std::make_shared<SM64::MovtexFactoryV0>(), RESOURCE_FORMAT_BINARY, "PaintingData",
                                    static_cast<uint32_t>(SM64::ResourceType::PaintingData), 0);
    loader->RegisterResourceFactory(std::make_shared<SM64::MovtexFactoryV0>(), RESOURCE_FORMAT_BINARY, "MacroObject",
                                    static_cast<uint32_t>(SM64::ResourceType::MacroObject), 0);

    loader->RegisterResourceFactory(std::make_shared<SM64::MovtexQuadFactoryV0>(), RESOURCE_FORMAT_BINARY, "MovtexQuad",
                                    static_cast<uint32_t>(SM64::ResourceType::MovtexQuad), 0);
    loader->RegisterResourceFactory(std::make_shared<SM64::PaintingFactoryV0>(), RESOURCE_FORMAT_BINARY, "Painting",
                                    static_cast<uint32_t>(SM64::ResourceType::Painting), 0);

    using SM64::ScriptFactoryV0, SM64::ScriptXMLFactoryV0;
    loader->RegisterResourceFactory(std::make_shared<ScriptFactoryV0>(Scripts::Kind::Level), RESOURCE_FORMAT_BINARY,
                                    "LevelScript", static_cast<uint32_t>(SM64::ResourceType::LevelScript), 0);
    loader->RegisterResourceFactory(std::make_shared<ScriptXMLFactoryV0>(Scripts::Kind::Level), RESOURCE_FORMAT_XML,
                                    "LevelScript", static_cast<uint32_t>(SM64::ResourceType::LevelScript), 0);
    loader->RegisterResourceFactory(std::make_shared<ScriptFactoryV0>(Scripts::Kind::Behavior), RESOURCE_FORMAT_BINARY,
                                    "BehaviorScript", static_cast<uint32_t>(SM64::ResourceType::BehaviorScript), 0);
    loader->RegisterResourceFactory(std::make_shared<ScriptXMLFactoryV0>(Scripts::Kind::Behavior), RESOURCE_FORMAT_XML,
                                    "BehaviorScript", static_cast<uint32_t>(SM64::ResourceType::BehaviorScript), 0);

    loader->RegisterResourceFactory(blobFactory, RESOURCE_FORMAT_BINARY, "Blob",
                                    static_cast<uint32_t>(Ship::ResourceType::Blob), 0);
    prevAltAssets = Port_FeatureInt("graphics.alt_assets", 0);
    ShipCompat::GetResourceManager()->SetAltAssetsEnabled(prevAltAssets);
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(ENABLE_SCRIPTING)
    PrepareCcmTexturePrefetch();
    if (gsFast3dWindow) {
        if (auto interpreter = gsFast3dWindow->GetInterpreterWeak().lock()) {
            SeedSharedHdTextures(*interpreter);
        }
    }
#endif

    Instance->AudioInit();
    Instance->LoadDictionary();
    Instance->LoadPlayerAnims();
    GhostshipGui::SetupGuiElements();
    DevConsole_Init();
    PortEnhancements_Init();
    ShipInit::InitAll();
#ifdef ENABLE_SCRIPTING
    if (auto scripts = ShipCompat::GetScriptLoader()) {
        try {
            scripts->LoadAll();
            ReportLoad(scripts);
        } catch (const std::exception& e) { SPDLOG_ERROR("Failed to load mods: {}", e.what()); }
    }
#endif
    CALL_EVENT(EngineReady);
}

void GameEngine::RunExtract(int argc, char* argv[]) {
    bool extractDone = false;
    ExtractSteps extractStep = ES_PORT_ARCHIVE;
    WindowsSteps windowsStep = WS_TEMP;
    auto wnd = std::dynamic_pointer_cast<Fast::Fast3dWindow>(ShipCompat::GetWindow());
    auto gui = wnd->GetGui();
    bool menuWasVisible = false;
    if (gui->GetMenu()->IsVisible()) {
        menuWasVisible = true;
        gui->GetMenu()->Hide();
    }

    // "Regenerate Game Assets" (menu) drops a marker instead of deleting sm64.o2r at
    // runtime, because the archive is held open (and can't be removed on Windows).
    // Honor it here on the next launch, before the archive is read or mounted.
    {
        std::error_code ec;
        const std::string marker = Ship::Context::GetPathRelativeToAppDirectory("regenerate_o2r", "sm64");
        if (std::filesystem::exists(marker, ec)) {
            const std::string o2r = Ship::Context::LocateFileAcrossAppDirs("sm64.o2r", "sm64");
            if (!o2r.empty()) {
                std::filesystem::remove(o2r, ec);
            }
            std::filesystem::remove(marker, ec);
        }
    }

    OTRVersion romArchiveVersion = DetectOTRVersion("sm64.o2r");

    const std::string romO2RPath = Ship::Context::LocateFileAcrossAppDirs("sm64.o2r", "sm64");
    bool found = std::filesystem::exists(romO2RPath);
    bool shouldRegen = !VerifyArchiveVersion(romArchiveVersion) && romArchiveVersion.major != INT16_MAX &&
                       !(romArchiveVersion.major == 0 && romArchiveVersion.minor == 0 && romArchiveVersion.patch == 0);
    if (found && IsArchiveGameVersionUnknown(romO2RPath)) {
        shouldRegen = true;
    }

    std::filesystem::path ownPath;
    std::vector<std::string> args = Romhack::ConsumeLaunchArgs(argc, argv);
#if !defined(__SWITCH__) && !defined(__WIIU__)
    GameExtractor extract;
    // --extract-romhack <rom> [--recipe <package>]
    for (size_t i = 0; i + 1 < args.size(); i++) {
        if (args[i] != "--extract-romhack") {
            continue;
        }
        const std::string rom = args[i + 1];
        GameExtractor hack;
        for (size_t j = 0; j + 1 < args.size(); j++) {
            if (args[j] == "--recipe") {
                for (const std::string& package : Romhack::ListRecipes()) {
                    if (std::filesystem::path(package).stem().string() == args[j + 1]) {
                        hack.SetRequestedRecipe(package);
                    }
                }
            }
        }
        if (!hack.LoadRom(rom) || !hack.GetRomhack().has_value()) {
            SPDLOG_ERROR("--extract-romhack: {} isn't a romhack with a recipe, or the base of the --recipe asked for",
                         rom);
            exit(1);
        }
        std::atomic<size_t> total = 0, count = 0;
        hack.Parse(total);
        const bool ok =
            hack.GenerateOTRTo(count, Ship::Context::GetAppBundlePath(), Ship::Context::GetAppDirectoryPath());
        SPDLOG_INFO("--extract-romhack: {} {}", rom, ok ? "extracted" : "failed: " + GameExtractor::sLastError);
        exit(ok ? 0 : 1);
    }
#endif
    PromptSteps promptStep = PS_FILE_CHECK;
    std::atomic<bool> extracting = false;
    bool showRomPicker = false;
#if !defined(__SWITCH__) && !defined(__WIIU__)
    // Multiple supported ROM versions detected: (full path, version name). When more
    // than one is present the user picks exactly one, since all versions produce the
    // single sm64.o2r and generating several would just overwrite it.
    std::vector<std::pair<std::string, std::string>> romChoices;
    std::atomic<size_t> extractCount{ 0 }, totalExtract{ 0 };
#endif
    std::atomic<size_t> compileCount{ 0 };
    std::string compileError;
    bool compileErrorDismissed = false;
    std::string installPath = Ship::Context::GetAppBundlePath();
    std::string file;

#if defined(__SWITCH__)
    if (!found) {
        Ship::Switch::ShowErrorApplet(
            "Missing O2R ROM Archives\n\n"
            "The sm64.o2r file is missing.\n"
            "Please generate a ROM O2R using the PC version, place it on the SD card and relaunch.");
    } else if (shouldRegen) {
        Ship::Switch::ShowErrorApplet(
            "Outdated ROM Archives\n\n"
            "Your sm64.o2r was created with an incompatible version of Ghostship.\n"
            "Please regenerate a new ROM O2R using the PC version, place it on the SD card and relaunch.");
    }
#else
    if (!std::filesystem::exists(installPath + "/assets")) {
        GhostshipGui::RegisterPopup("Extractor assets not found",
                                    "No O2R files found. Missing 'assets/' folder needed to generate OTR file.\nPlease "
                                    "re-extract them from the download or.\n\nExiting...",
                                    "OK", "", [&]() {
                                        gsFast3dWindow = nullptr;
                                        context = nullptr;
                                        exit(1);
                                    });
    } else if (shouldRegen) {
        GhostshipGui::RegisterPopup("Outdated ROM Archives",
                                    "Your sm64.o2r was created with incompatible versions of Ghostship.\nYou will "
                                    "now be redirected to re-extract them.");
        std::error_code ec;
        std::filesystem::remove(romO2RPath, ec);
    }
#endif
    std::shared_ptr<BS::thread_pool> threadPool = std::make_shared<BS::thread_pool>(1);
    while (true) {
#ifdef USE_NETWORKING
        auto satellaPhase = Satella::Client::Instance().GetPhase();
        bool satellaActive = satellaPhase == Satella::Phase::Connecting || satellaPhase == Satella::Phase::FetchingKeys;
#else
        bool satellaActive = false;
#endif
        if (extractDone && sRomArchiveFailed) {
            // The archive is present but unreadable. Loading it again every frame only leaks, so set it
            // aside and go back to the setup prompt instead.
            if (GhostshipGui::PopupsQueued() == 0) {
                GhostshipGui::RegisterPopup(
                    "Game Archive Error",
                    "The saved game archive could not be opened.\nIt will be set aside so you can generate it again "
                    "from your ROM.\n\nCheck the logs for details.",
                    "OK", "", [&]() {
                        const std::string o2r = Ship::Context::LocateFileAcrossAppDirs("sm64.o2r", "sm64");
                        std::error_code ec;
                        std::filesystem::rename(o2r, o2r + ".unreadable", ec);
                        sRomArchiveFailed = false;
                        extractDone = false;
                        extractStep = ES_EXTRACT;
                        promptStep = PS_FILE_CHECK;
                    });
            }
            goto render;
        }
        if (extractDone && !satellaActive && (compileError.empty() || compileErrorDismissed)) {
            break;
        }
        if (GhostshipGui::PopupsQueued() > 0 || extracting || showRomPicker || totalScripts > 0 || satellaActive) {
            goto render;
        }
        switch (extractStep) {
            case ES_PORT_ARCHIVE: {
                // if (portArchiveVersionMatch) {
#if defined(_WIN32) && !defined(__WINRT__)
                extractStep = ES_WINDOWS;
#elif (defined(__WIIU__) || defined(__SWITCH__))
                extractStep = ES_VERIFY;
#else
                extractStep = args.empty() ? ES_EXTRACT : ES_EXTRACT_ARGS;
#endif
                /*} else {
                    std::string msg;

    #if defined(__SWITCH__)
                    msg = "\x1b[4;2HPlease re-extract it from the download.\n"
                        "\x1b[6;2HPress the Home button to exit...";
    #elif defined(__WIIU__)
                    msg = "Please extract the soh.o2r from the Ship of Harkinian download\nto your folder.\n\nPress "
                        "and hold the power\n"
                        "button to shutdown...";
    #else
                    msg =
                        "Please extract the soh.o2r from the Ship of Harkinian download to your folder.\n\nExiting...";
    #endif
                    std::string title =
                        !std::filesystem::exists(assets_path) ? "Missing ghostship.o2r" : "ghostship.o2r is outdated";
                    GhostshipGui::RegisterPopup(title, msg, "OK", "", [&]() { exit(1); });
                }
                continue;*/
            }
            case ES_WINDOWS: {
                switch (windowsStep) {
                    case WS_TEMP: {
#if defined(_WIN32) && !defined(__WINRT__)
                        char* tempVar = getenv("TEMP");
                        std::filesystem::path tempPath;
                        try {
                            tempPath = std::filesystem::canonical(tempVar);
                        } catch (std::filesystem::filesystem_error const& ex) {
                            std::string userPath = getenv("USERPROFILE");
                            userPath.append("\\AppData\\Local\\Temp");
                            tempPath = std::filesystem::canonical(userPath);
                        }
                        wchar_t buffer[MAX_PATH];
                        GetModuleFileName(NULL, buffer, _countof(buffer));
                        ownPath = std::filesystem::canonical(buffer).parent_path();
                        if (IsSubpath(ownPath, tempPath)) {
                            GhostshipGui::RegisterPopup(
                                "Ghostship Path Error",
                                "Ghostship is running in a temp folder.\nExtract the .zip and run again.", "OK", "",
                                [&]() {
                                    threadPool = nullptr;
                                    gsFast3dWindow = nullptr;
                                    context = nullptr;
                                    exit(0);
                                });
                        } else {
                            windowsStep = WS_PERMS;
                        }
#endif
                        continue;
                    }
                    case WS_PERMS: {
                        FILE* tfile = fopen("./text.txt", "w");
                        std::filesystem::path tfolder = std::filesystem::path("./test/");
                        bool error = false;
                        try {
                            create_directories(tfolder);
                        } catch (std::filesystem::filesystem_error const& ex) { error = true; }
                        if (tfile == NULL || error) {
                            GhostshipGui::RegisterPopup(
                                "Ghostship Permissions Error",
                                "Ghostship does not have proper file permissions.\nPlease move it to a "
                                "folder that does and run again.",
                                "OK", "", [&]() {
                                    fclose(tfile);
                                    PathTestCleanup(tfile);
                                    threadPool = nullptr;
                                    gsFast3dWindow = nullptr;
                                    context = nullptr;
                                    exit(0);
                                });
                        } else {
                            fclose(tfile);
                            if (!PathTestCleanup(tfile)) {
                                GhostshipGui::RegisterPopup(
                                    "Ghostship Permissions Error",
                                    "Ghostship does not have proper file permissions.\nPlease move it to a "
                                    "folder that does and run again.",
                                    "OK", "", [&]() {
                                        threadPool = nullptr;
                                        gsFast3dWindow = nullptr;
                                        context = nullptr;
                                        exit(0);
                                    });
                            }
                            windowsStep = WS_ONEDRIVE;
                        }
                        continue;
                    }
                    case WS_ONEDRIVE: {
                        if (ownPath.string().find("OneDrive") != std::string::npos) {
                            GhostshipGui::RegisterPopup(
                                "Ghostship Path Error",
                                "Ghostship appears to be in a OneDrive folder, which will cause issues.\n"
                                "Please move it to a folder outside of OneDrive, like the root of a\n"
                                "drive (e.g. \"C:\\Games\\Ghostship\").",
                                "OK", "", [&]() {
                                    threadPool = nullptr;
                                    gsFast3dWindow = nullptr;
                                    context = nullptr;
                                    exit(0);
                                });
                        } else {
                            windowsStep = WS_DONE;
                            if (args.size() > 0) {
                                extractStep = ES_EXTRACT_ARGS;
                            } else {
                                extractStep = ES_EXTRACT;
                            }
                        }
                        continue;
                    }
                    default:
                        continue;
                }
                break;
            }
            case ES_EXTRACT_ARGS: {
#if !defined(__SWITCH__) && !defined(__WIIU__)
                if (args.size() == 0) {
                    GhostshipGui::RegisterPopup(
                        "Run Ghostship", "All files have been processed. Run Ghostship?", "Yes", "No",
                        [&]() {
                            if (!std::filesystem::exists(Ship::Context::GetAppDirectoryPath("sm64") + "/sm64.o2r")) {
                                extractStep = ES_EXTRACT;
                                promptStep = PS_FILE_CHECK;
                            } else {
                                extractStep = ES_VERIFY;
                            }
                        },
                        [&]() {
                            threadPool = nullptr;
                            gsFast3dWindow = nullptr;
                            context = nullptr;
                            exit(0);
                        });
                    break;
                }
                file = args.at(0);
                args.erase(args.begin());
                extract = GameExtractor();
                if (extract.RunStandalone(file)) {
                    bool doExtract = true;
                    std::string archive = "sm64.o2r";
                    if (std::filesystem::exists(Ship::Context::GetAppDirectoryPath("sm64") + "/" + archive)) {
                        std::string msg = "Archive for current ROM, " + archive + ", already exists.\nExtract again?";
                        GhostshipGui::RegisterPopup(
                            "Confirm Re-extract", msg.c_str(), "Yes", "No",
                            [&]() {
                                extracting = true;
                                threadPool->submit_task([&]() -> void {
                                    extract.Parse(totalExtract, "sm64");
                                    extract.GenerateOTR(extractCount, "sm64");
                                    extracting = false;
                                    extractCount = totalExtract = 0;
                                    // Ghostship consumes a single sm64.o2r, so one archive is all we
                                    // generate — stop here instead of looping over the remaining ROMs
                                    // (which would just overwrite this o2r with another version).
                                    args.clear();
                                    extractStep = ES_VERIFY;
                                });
                            },
                            // Declined re-extract: keep the existing o2r and stop, don't process more ROMs.
                            [&]() {
                                args.clear();
                                extractStep = ES_VERIFY;
                            });
                    } else {
                        extracting = true;
                        threadPool->submit_task([&]() -> void {
                            extract.Parse(totalExtract, "sm64");
                            extract.GenerateOTR(extractCount, "sm64");
                            extracting = false;
                            extractCount = totalExtract = 0;
                            // One sm64.o2r generated — done. Don't overwrite it with other ROM versions.
                            args.clear();
                            extractStep = ES_VERIFY;
                        });
                    }
                } else {
                    bool open = true;
                    std::string msg = "File\n" + std::string(file) + "\nis not a ROM or does not match supported ROMs.";
                    GhostshipGui::RegisterPopup("Ghostship ROM Error", msg.c_str());
                }
#else
                extractStep = ES_VERIFY;
#endif
                break;
            }
            case ES_EXTRACT: {
#if !defined(__SWITCH__) && !defined(__WIIU__)
                switch (promptStep) {
                    case PS_FILE_CHECK: {
                        const bool romO2RExists =
                            std::filesystem::exists(Ship::Context::LocateFileAcrossAppDirs("sm64.o2r", "sm64"));

                        if (romO2RExists) {
                            extractStep = ES_VERIFY;
                            continue;
                        }
#ifdef __EMSCRIPTEN__
                        promptStep = PS_WEB_CHOICE;
#else
                        GhostshipGui::RegisterPopup(
                            "No O2R Files", "No O2R files found. Generate one now?", "Yes", "No",
                            [&]() { promptStep = PS_LOCAL; },
                            [&]() {
                                threadPool = nullptr;
                                gsFast3dWindow = nullptr;
                                context = nullptr;
                                exit(0);
                            });
#endif
                        continue;
                    }
#ifdef __EMSCRIPTEN__
                    case PS_WEB_CHOICE: {
                        promptStep = PS_WAIT;
                        GhostshipGui::RegisterPopup(
                            "Set Up Game Files",
                            "No game archive found.\n\nGenerate one from a Super Mario 64 ROM, or load an existing "
                            "sm64.o2r you generated earlier?",
                            "Generate from ROM", "Use existing O2R", [&]() { promptStep = PS_FIRST; },
                            [&]() { promptStep = PS_WEB_UPLOAD; });
                        continue;
                    }
                    case PS_WEB_UPLOAD: {
                        // Blocks (ASYNCIFY) until the user picks a file or cancels.
                        const std::string dest = Ship::Context::GetAppDirectoryPath("sm64") + "/sm64.o2r";
                        if (WebFilePicker_PickInto(".o2r", dest.c_str())) {
                            extractStep = ES_VERIFY;
                        } else {
                            promptStep = PS_WEB_CHOICE;
                        }
                        continue;
                    }
#endif
                    case PS_LOCAL: {
                        extract = GameExtractor();
                        romChoices =
                            extract.FindSupportedRoms({ installPath, Ship::Context::GetAppDirectoryPath("sm64") });
                        if (romChoices.size() > 1) {
                            // Several versions found — show a picker so the user chooses which
                            // one to extract (see romChoices note above).
                            promptStep = PS_WAIT;
                            showRomPicker = true;
                        } else if (romChoices.size() == 1) {
                            promptStep = PS_WAIT;
                            std::string msg = "Found " + romChoices[0].second + ".\nGenerate game files from it?";
                            GhostshipGui::RegisterPopup(
                                "ROM found", msg.c_str(), "Yes", "No",
                                [&]() {
                                    file = romChoices[0].first;
                                    extract.RunStandalone(file);
                                    extracting = true;
                                    threadPool->submit_task([&]() -> void {
                                        extract.Parse(totalExtract, "sm64");
                                        extract.GenerateOTR(extractCount, "sm64");
                                        extracting = false;
                                        extractCount = totalExtract = 0;
                                        extractStep = ES_VERIFY;
                                    });
                                },
                                [&]() { promptStep = PS_FIRST; });
                        } else {
                            promptStep = PS_FIRST;
                        }
                        continue;
                    }
                    case PS_FIRST: {
                        if (args.empty() && !extract.SelectGameFromUI()) {
#ifdef __WINRT__
                            promptStep = PS_WAIT;
                            GhostshipGui::RegisterPopup(
                                "Add Your ROM",
                                "Upload baserom.us.z64 or sm64.o2r to this app's LocalState folder\nusing the Xbox "
                                "Device Portal, then choose Retry.",
                                "Retry", "Exit", [&]() { promptStep = PS_FILE_CHECK; },
                                [&]() {
                                    threadPool = nullptr;
                                    gsFast3dWindow = nullptr;
                                    context = nullptr;
                                    exit(0);
                                });
#else
                            promptStep = PS_FILE_CHECK;
#endif
                            continue;
                        }
                        if (const auto romhack = extract.GetRomhack()) {
                            const std::string msg = romhack->info.name +
                                                    " is a romhack and loads on top of the base game.\n"
                                                    "Pick a vanilla Super Mario 64 ROM first, then add the romhack "
                                                    "from Mods > Romhacks.";
                            promptStep = PS_WAIT;
                            GhostshipGui::RegisterPopup("Base Game Required", msg.c_str(), "OK", "",
                                                        [&]() { promptStep = PS_FILE_CHECK; });
                            continue;
                        }
                        extracting = true;
                        file = extract.GetRomPath();
                        threadPool->submit_task([&]() -> void {
                            extract.Parse(totalExtract, "sm64");
                            extract.GenerateOTR(extractCount, "sm64");
                            extracting = false;
                            extractStep = ES_VERIFY;
                            extractCount = 0;
                            totalExtract = 0;
                        });
                        continue;
                    }
                    default:
                        break;
                }
#else
                extractStep = ES_VERIFY;
#endif
                break;
            }
            case ES_VERIFY: {
                const bool romO2RExists =
                    std::filesystem::exists(Ship::Context::LocateFileAcrossAppDirs("sm64.o2r", "sm64"));

                if (!romO2RExists) {
                    if (GhostshipGui::PopupsQueued() == 0) {
                        std::string errorMsg = "No ROM O2R file detected.\nPlease generate a ROM O2R and relaunch.";
#if !defined(__SWITCH__) && !defined(__WIIU__)
                        if (!GameExtractor::sLastError.empty()) {
                            // Word-wrap the raw Torch error so the popup stays readable.
                            std::string wrapped = GameExtractor::sLastError;
                            const size_t wrapCol = 80;
                            size_t pos = 0;
                            while (pos + wrapCol < wrapped.size()) {
                                size_t breakAt = wrapped.rfind(' ', pos + wrapCol);
                                if (breakAt == std::string::npos || breakAt <= pos) {
                                    breakAt = pos + wrapCol;
                                }
                                wrapped.insert(breakAt, "\n");
                                pos = breakAt + 1;
                            }
                            errorMsg = "ROM extraction failed:\n\n" + wrapped;
                            const auto problems = LogFeed::CapturedProblems(5);
                            if (!problems.empty()) {
                                errorMsg += "\n\nWhat it logged last:";
                                for (const auto& line : problems) {
                                    errorMsg += "\n- " +
                                                (line.text.size() > 110 ? line.text.substr(0, 107) + "..." : line.text);
                                }
                            }
                            errorMsg += "\n\nThe full log is in logs/Ghostship.log.";
                        }
#endif
                        GhostshipGui::RegisterPopup("Extraction Error", errorMsg.c_str(), "OK", "", [&]() {
                            threadPool = nullptr;
                            gsFast3dWindow = nullptr;
                            context = nullptr;
                            exit(0);
                        });
                    }
                    // Extraction didn't produce an o2r — do not fall through to compile.
                    continue;
                }

                extractStep = GS_COMPILE;
                continue;
            }
            case GS_COMPILE: {
#ifdef USE_NETWORKING
                if (CVarGetInteger(CVAR_DEVELOPER_TOOLS("Satella"), 1) == 1) {
                    threadPool->submit_task([&]() -> void {
                        Satella::Client::Instance().Execute();
                        extractStep = GS_LOAD;
                    });
                    extractStep = GS_WAIT;
                } else {
                    extractStep = GS_LOAD;
                }
#else
                extractStep = GS_LOAD;
#endif
                continue;
            }
            case GS_WAIT:
                SPDLOG_INFO("Waiting for satella...");
                break;
            case GS_LOAD: {
                LoadResourceFiles();
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(ENABLE_SCRIPTING)
                // Loading finished synchronously. Leave the startup image visible until the game renders.
                extractDone = true;
#else
                threadPool->submit_task([&]() -> void {
#ifdef ENABLE_SCRIPTING
                    const auto errors =
                        CompileScripts([&](const std::string& name) { file = name; }, [&]() { compileCount++; });
                    for (const auto& error : errors) {
                        compileError += (compileError.empty() ? "" : "\n\n") + error.second;
                    }
                    if (!errors.empty()) {
                        mLastCompileScript = errors.front().first;
                        mLastCompileError = errors.front().second;
                    }
#endif
                    extractDone = true;
                });
#endif
                extractStep = GS_LOADING;
                continue;
            }
            case GS_LOADING:
                // Resources are loading on the pool; keep rendering until extractDone flips.
                break;
            default:
                break;
        }

    render:
        if (!WindowIsRunning()) {
            threadPool = nullptr;
            gsFast3dWindow = nullptr;
            context = nullptr;
            exit(0);
        }
        // Process window events for resize, mouse, keyboard events
        wnd->HandleEvents();

#ifdef __IOS__
        if (!IsIPadActive()) {
            SDL_Delay(25);
            continue;
        }
#endif
        // Skip dropped frames before pushing frame-local ImGui state.
        if (!wnd->IsFrameReady()) {
            continue;
        }

        UIWidgets::Colors themeColor =
            static_cast<UIWidgets::Colors>(CVarGetInteger(CVAR_SETTING("Menu.Theme"), UIWidgets::Colors::LightBlue));
        ImGui::PushStyleColor(ImGuiCol_TitleBgActive, UIWidgets::ColorValues.at(themeColor));
        ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, UIWidgets::ColorValues.at(UIWidgets::Colors::DarkGray));
        gui->StartDraw();
        gsFast3dWindow->StartFrame();
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
        // Retain loader output without moving the owned-marker check into startup.
        if (auto interpreter = gsFast3dWindow->GetInterpreterWeak().lock()) {
            PublishGameplayViewport(*gsFast3dWindow, *interpreter, GameplayViewportSource::Loader, 0, PhaseNoSlot);
        }
#endif
        gsFast3dWindow->RunGuiOnly();

#if !defined(__SWITCH__) && !defined(__WIIU__)
        // Version picker: shown when multiple supported ROMs are present so the user
        // chooses which single version to extract into sm64.o2r.
        if (showRomPicker && !ImGui::IsPopupOpen("Select ROM Version")) {
            ImGui::OpenPopup("Select ROM Version");
        }
        if (showRomPicker) {
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 3.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f, 8.0f));
            auto pickerColor = UIWidgets::ColorValues.at(THEME_COLOR);
            ImGui::PushStyleColor(ImGuiCol_TitleBgActive, pickerColor);
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(pickerColor.x, pickerColor.y, pickerColor.z, 0.6f));
            ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.0f, 0.0f, 0.0f, 0.3f));
            if (ImGui::BeginPopupModal("Select ROM Version", NULL,
                                       ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoResize |
                                           ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                                           ImGuiWindowFlags_NoSavedSettings)) {
                ImGui::Text("Multiple game versions were found.");
                ImGui::TextDisabled("Only one sm64.o2r is generated, so pick the version to use:");
                ImGui::Spacing();
                for (size_t i = 0; i < romChoices.size(); i++) {
                    const auto& choice = romChoices[i];
                    std::string label =
                        choice.second + "##rom" + std::to_string(i); // version name; path shown as tooltip
                    if (ImGui::Button(label.c_str(), ImVec2(420.0f, 0.0f))) {
                        file = choice.first;
                        extract.RunStandalone(file);
                        showRomPicker = false;
                        extracting = true;
                        threadPool->submit_task([&]() -> void {
                            extract.Parse(totalExtract, "sm64");
                            extract.GenerateOTR(extractCount, "sm64");
                            extracting = false;
                            extractCount = totalExtract = 0;
                            extractStep = ES_VERIFY;
                        });
                        ImGui::CloseCurrentPopup();
                    }
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("%s", choice.first.c_str());
                    }
                }
                ImGui::Spacing();
                if (ImGui::Button("Browse for a different ROM...", ImVec2(420.0f, 0.0f))) {
                    showRomPicker = false;
                    promptStep = PS_FIRST; // falls through to the file dialog
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            ImGui::PopStyleColor(3);
            ImGui::PopStyleVar(2);
        }

        // The extraction's warnings and errors, for its window and for the error popup if it fails.
        static bool sCapturingExtraction = false;
        if (extracting && !sCapturingExtraction) {
            LogFeed::BeginCapture();
            sCapturingExtraction = true;
        } else if (!extracting && sCapturingExtraction) {
            LogFeed::EndCapture();
            sCapturingExtraction = false;
        }
        if (extracting && !ImGui::IsPopupOpen("ROM Extraction")) {
            ImGui::OpenPopup("ROM Extraction");
        }
        if (extracting) {
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 3.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f, 8.0f));
            auto color = UIWidgets::ColorValues.at(THEME_COLOR);
            ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(color.x, color.y, color.z, 0.6f));
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(color.x, color.y, color.z, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.0f, 0.0f, 0.0f, 0.3f));
            if (ImGui::BeginPopupModal("ROM Extraction", NULL,
                                       ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoResize |
                                           ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                                           ImGuiWindowFlags_NoSavedSettings)) {
                float progress = (totalExtract > 0 ? (float)extractCount / (float)totalExtract : 0.0f) * 100.0f;
                if (progress > 100.0f) {
                    progress = 100.0f;
                }
                const bool counting = totalExtract > 0 && extractCount > 0;
                const bool done = counting && roundf(progress) == 100.0f;
                auto filename = std::filesystem::path(file).filename().string();

                // Status line
                if (done) {
                    ImGui::Text("Done! Finishing up...");
                } else if (counting) {
                    ImGui::Text("Extracting %s...", filename.c_str());
                    // Live per-asset feedback (truncated to fit), like Lighthouse.
                    if (Companion::Instance != nullptr && !Companion::Instance->GetCurrentAssetName().empty()) {
                        std::string assetName = Companion::Instance->GetCurrentAssetName();
                        const float maxWidth = 600.0f - ImGui::GetStyle().WindowPadding.x * 2.0f;
                        if (ImGui::CalcTextSize(assetName.c_str()).x > maxWidth) {
                            const std::string ellipsis = "...";
                            const float ellipsisWidth = ImGui::CalcTextSize(ellipsis.c_str()).x;
                            while (assetName.size() > 3 &&
                                   ImGui::CalcTextSize(assetName.c_str()).x > maxWidth - ellipsisWidth) {
                                assetName.pop_back();
                            }
                            assetName += ellipsis;
                        }
                        ImGui::TextDisabled("%s", assetName.c_str());
                    } else {
                        ImGui::TextDisabled(" ");
                    }
                } else {
                    ImGui::Text("Reading %s...", filename.c_str());
                    ImGui::TextDisabled("Please wait, this can take a moment.");
                }

                // Progress bar
                std::string overlay =
                    counting ? fmt::format("{:.0f}%", progress) : (std::string) "Reading ROM, please wait...";
                ImGui::ProgressBar(counting ? progress / 100.0f : -1.0f * (float)ImGui::GetTime(),
                                   ImVec2(600.0f, 50.0f), overlay.c_str());

                const auto problems = LogFeed::CapturedProblems(50);
                if (!problems.empty()) {
                    const float lines = (float)std::min<size_t>(problems.size(), 6);
                    if (ImGui::BeginChild("##extractlog",
                                          ImVec2(600.0f, ImGui::GetTextLineHeightWithSpacing() * lines + 8.0f),
                                          ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar)) {
                        const bool atBottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 1.0f;
                        for (const auto& line : problems) {
                            const ImVec4 lineColor = line.level >= spdlog::level::err ? ImVec4(1.0f, 0.4f, 0.4f, 1.0f)
                                                                                      : ImVec4(1.0f, 0.85f, 0.3f, 1.0f);
                            ImGui::TextColored(lineColor, "%s", line.text.c_str());
                        }
                        if (atBottom) {
                            ImGui::SetScrollHereY(1.0f);
                        }
                    }
                    ImGui::EndChild();
                }
                ImGui::EndPopup();
            }
            ImGui::PopStyleColor(3);
            ImGui::PopStyleVar(2);
        }

#endif
#ifndef __SWITCH__
        bool ghostshipPopupActive = totalScripts > 0 || satellaActive;
#else
        bool ghostshipPopupActive = totalScripts > 0;
#endif
        if (ghostshipPopupActive && !ImGui::IsPopupOpen("Ghostship")) {
            ImGui::OpenPopup("Ghostship");
        }
        if (ghostshipPopupActive) {
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 3.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f, 8.0f));
            auto color = UIWidgets::ColorValues.at(THEME_COLOR);
            ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(color.x, color.y, color.z, 0.6f));
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(color.x, color.y, color.z, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.0f, 0.0f, 0.0f, 0.3f));
            if (ImGui::BeginPopupModal("Ghostship", NULL,
                                       ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoResize |
                                           ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                                           ImGuiWindowFlags_NoSavedSettings)) {
#ifdef USE_NETWORKING
                if (satellaActive) {
                    const char* msg = satellaPhase == Satella::Phase::Connecting ? "Connecting to Satella..."
                                                                                 : "Retrieving public keys...";
                    ImGui::Text("%s", msg);
                    ImGui::ProgressBar(-1.0f * (float)ImGui::GetTime(), ImVec2(600.0f, 20.0f), "");
                    if (totalScripts > 0) {
                        ImGui::Spacing();
                    }
                }
#endif
                if (totalScripts > 0) {
                    float progress = (float)compileCount / (float)totalScripts * 100.0f;
                    ImGui::Text("Loading %s...%s", file.c_str(),
                                roundf(progress) == 100.0f ? " Done. Finishing up." : "");
                    std::string overlay = compileCount > 0 ? fmt::format("{:.0f}%", progress) : "Starting Up";
                    ImGui::ProgressBar(progress / 100.0f, ImVec2(600.0f, 50.0f), overlay.c_str());
                    if (!compileError.empty()) {
                        ImGui::Spacing();
                        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.4f, 0.4f, 1.0f));
                        ImGui::Text(ICON_FA_EXCLAMATION_TRIANGLE " Build failed:");
                        ImGui::PopStyleColor();
                        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.08f, 0.08f, 0.08f, 1.0f));
                        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.45f, 0.45f, 1.0f));
                        ImGui::InputTextMultiline("##compileError", const_cast<char*>(compileError.c_str()),
                                                  compileError.size() + 1, ImVec2(600.0f, 110.0f),
                                                  ImGuiInputTextFlags_ReadOnly);
                        ImGui::PopStyleColor(2);
                        ImGui::Spacing();
                        if (ImGui::Button("Close", ImVec2(600.0f, 0.0f))) {
                            compileErrorDismissed = true;
                        }
                    }
                }
                ImGui::EndPopup();
            }
            ImGui::PopStyleColor(3);
            ImGui::PopStyleVar(2);
        }
        gui->EndDraw();
        gsFast3dWindow->EndFrame();
        ImGui::PopStyleColor(2);
    }
    threadPool = nullptr;

#if defined(__WIIU__)
    Ship::WiiU::Init(appShortName);
#endif

#if not defined(__SWITCH__) && not defined(__WIIU__)
    CheckAndCreateModFolder();
#endif
    if (menuWasVisible) {
        gui->GetMenu()->Show();
    }
}

ImFont* GameEngine::CreateFontWithSize(float size, std::string fontPath) {
    auto mImGuiIo = &ImGui::GetIO();
    ImFont* font;
    // Rasterize the glyph atlas at higher density so menu text stays sharp on HiDPI displays
    // (Retina, and browsers on such displays). Bake at backingScale * maxMenuScale so the runtime
    // ImGui Menu Scaling setting (FontGlobalScale) only ever downsamples the atlas rather than
    // stretching it blurry. lus reports 1 on standard-DPI displays, which keeps this a no-op there.
    float rasterDensity = 1.0f;
    constexpr float kMaxMenuScale = 2.0f; // keep in sync with imguiScaleOptionToValue's max
    const float backingScale = ShipCompat::GetWindow()->GetGui()->GetDpiScale();
    if (backingScale > 1.0f) {
        rasterDensity = backingScale * kMaxMenuScale;
    }
    if (fontPath == "") {
        ImFontConfig fontCfg = ImFontConfig();
        fontCfg.OversampleH = fontCfg.OversampleV = 1;
        fontCfg.PixelSnapH = true;
        fontCfg.SizePixels = size;
        fontCfg.RasterizerDensity = rasterDensity;
        font = mImGuiIo->Fonts->AddFontDefault(&fontCfg);
    } else {
        auto initData = std::make_shared<Ship::ResourceInitData>();
        ImFontConfig config;
        config.FontDataOwnedByAtlas = false;
        config.RasterizerDensity = rasterDensity;

        initData->Format = RESOURCE_FORMAT_BINARY;
        initData->Type = static_cast<uint32_t>(RESOURCE_TYPE_FONT);
        initData->ResourceVersion = 0;
        initData->Path = fontPath;
        std::shared_ptr<Ship::Font> fontData = std::static_pointer_cast<Ship::Font>(
            ShipCompat::GetResourceManager()->LoadResource(fontPath, false, initData));
        font = mImGuiIo->Fonts->AddFontFromMemoryTTF(fontData->Data, fontData->DataSize, size, &config);
    }
    // FontAwesome fonts need to have their sizes reduced by 2.0f/3.0f in order to align correctly
    float iconFontSize = size * 2.0f / 3.0f;
    static const ImWchar sIconsRanges[] = { ICON_MIN_FA, ICON_MAX_16_FA, 0 };
    ImFontConfig iconsConfig;
    iconsConfig.MergeMode = true;
    iconsConfig.PixelSnapH = true;
    iconsConfig.GlyphMinAdvanceX = iconFontSize;
    iconsConfig.RasterizerDensity = rasterDensity;
    mImGuiIo->Fonts->AddFontFromMemoryCompressedBase85TTF(fontawesome_compressed_data_base85, iconFontSize,
                                                          &iconsConfig, sIconsRanges);

    return font;
}

void GameEngine::ScaleImGui() {
    int32_t imGuiScaleIndex = CVarGetInteger("gSettings.ImGuiScale", defaultImGuiScale);
    if (imGuiScaleIndex == previousImGuiScaleIndex) {
        return;
    }

    float scale = imguiScaleOptionToValue[imGuiScaleIndex];
    float newScale = scale / previousImGuiScale;
    ImGui::GetStyle().ScaleAllSizes(newScale);
    ImGui::GetIO().FontGlobalScale = scale;
    previousImGuiScale = scale;
    previousImGuiScaleIndex = imGuiScaleIndex;
}

void GameEngine::LoadScripts() {
#ifdef ENABLE_SCRIPTING
    auto scripting = ShipCompat::GetScriptLoader();
    Notification::Emit(
        { .message = "Loading mods this may take a while...", .remainingTime = (totalScripts * 5.0f), .mute = true });
    auto notification = std::make_shared<Notification::Options>();
    notification->mute = true;
    notification->remainingTime = 7.0f;
    int scriptNum = 0;
    this->mLastCompileError.clear();
    this->mLastCompileScript.clear();
    const auto errors = CompileScripts(
        [&](const std::string& name) {
            notification->message = fmt::format("Loading {} ({}/{})", name, ++scriptNum, this->totalScripts);
            Notification::Emit(*notification);
        },
        nullptr);
    for (const auto& [name, error] : errors) {
        Notification::Emit({ .message = "Failed to build " + name,
                             .messageColor = ImVec4(1.0f, 0.5f, 0.5f, 1.0f),
                             .remainingTime = 8.0f,
                             .mute = true });
    }
    if (!errors.empty()) {
        this->mLastCompileScript = errors.front().first;
        this->mLastCompileError = errors.front().second;
        CVarSetInteger(CVAR_WINDOW("ModBuildLog"), 1);
        CVarSave();
    }

    try {
        scripting->LoadAll();
        ReportLoad(scripting);
        Notification::Emit({ .message = "Finished loading mods!", .remainingTime = 5.0f, .mute = true });
    } catch (std::exception& e) {
        SPDLOG_ERROR("Failed to load scripts: {}", e.what());
        Notification::Emit({ .message = "Failed to load some mods, check logs for details.",
                             .messageColor = ImVec4(1.0f, 0.5f, 0.5f, 1.0f),
                             .remainingTime = 5.0f,
                             .mute = true });
    }
#endif // ENABLE_SCRIPTING
}

void GameEngine::Create(int argc, char* argv[]) {
    const auto instance = Instance = new GameEngine();
    instance->RunExtract(argc, argv);
    instance->FinishInit();
}

void GameEngine::Destroy() {
#ifdef __IOS__
    SDL_DelEventWatch(WatchIPadLifecycle, nullptr);
#endif
    SaveFileFinishAchievementWrites();
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(ENABLE_SCRIPTING)
    ShipCompat::GetResourceManager()->StopActSelectTexturePrefetch();
    if (sCcmTexturePrefetchEnabled) {
        ShipCompat::GetResourceManager()->StopCcmTexturePrefetch();
    }
#endif
    GhostshipGui::Destroy();
    // Persist the window state (fullscreen, size, position) here. GameEngine::Instance is never deleted, so the
    // Ship::Context it holds is never destroyed and the save in Context::~Context never runs on quit.
    if (auto window = ShipCompat::GetWindow()) {
        window->SaveWindowToConfig();
    }
    if (auto config = ShipCompat::GetConfig()) {
        config->Save();
    }
    AudioExit();
#ifdef GHOSTSHIP_SWITCH_DEKO3D
    if (gsFast3dWindow) {
        gsFast3dWindow->ShutdownNativeRenderer();
    }
#endif
    gsFast3dWindow = nullptr;
#ifdef __SWITCH__
    Ship::Switch::Exit();
#endif
    auto& pool = GameEngine::Instance->memoryPool;

    for (auto& entry : pool) {
        if (entry.addr != nullptr) {
            std::free(entry.addr);
        }
    }

    pool.clear();
}

void GameEngine::StartFrame() const {
    using Ship::KbScancode;
    const int32_t dwScancode = ShipCompat::GetWindow()->GetLastScancode();
    ShipCompat::GetWindow()->SetLastScancode(-1);

    CALL_EVENT(KeyboardInput, dwScancode);

    switch (dwScancode) {
        case KbScancode::LUS_KB_TAB: {
            // Toggle HD Assets, unless a romhack or mod has locked them.
            if (Features::IsLocked("graphics.alt_assets")) {
                break;
            }
            CVarSetInteger("gEnhancements.Mods.AlternateAssets",
                           !CVarGetInteger("gEnhancements.Mods.AlternateAssets", 0));
            break;
        }
        default:
            break;
    }
}

uint32_t GameEngine::GetInterpolationFPS() {
#if defined(GHOSTSHIP_SWITCH_DEKO3D) || defined(__IOS__)
    // The engine already owns the window it added to the context. Reuse it
    // here so each recording check avoids a walk of the component list.
    auto window = gsFast3dWindow ? gsFast3dWindow : ShipCompat::GetWindow();
#else
    auto window = ShipCompat::GetWindow();
#endif
    if (Port_FeatureInt("graphics.match_refresh_rate", 0)) {
        return window->GetCurrentRefreshRate();
    } else if (CVarGetInteger(CVAR_VSYNC_ENABLED, 1) || !window->CanDisableVerticalSync()) {
        return std::min<uint32_t>(window->GetCurrentRefreshRate(),
                                  Port_FeatureInt("graphics.interpolation_fps", 30));
    }
    return Port_FeatureInt("graphics.interpolation_fps", 30);
}

// Audio

void GameEngine::HandleAudioThread() {
    while (audio.running) {
        {
            std::unique_lock<std::mutex> Lock(audio.mutex);
            while (!audio.processing && audio.running) {
                audio.cv_to_thread.wait(Lock);
            }

            if (!audio.running) {
                break;
            }
        }
        std::unique_lock<std::mutex> Lock(audio.mutex);

        int samples_left = AudioPlayerBuffered();
        u32 num_audio_samples = samples_left < AudioPlayerGetDesiredBuffered() ? SAMPLES_HIGH : SAMPLES_LOW;
        const u32 stereo_frames = num_audio_samples * NUM_AUDIO_CHANNELS;
        const u32 sample_count = stereo_frames * 2;

        const float music_vol = CVarGetInteger("gSettings.Volume.MainMusic", 100) / 100.0f;
        const float sfx_vol = CVarGetInteger("gSettings.Volume.SFX", 100) / 100.0f;
        // Mod music (port/api/sound.h) stands in for the level music while it plays.
        gSequencePlayers[SEQ_PLAYER_LEVEL].gameVolume = ModSound::MusicActive() ? 0.0f : music_vol;

        s16 audio_buffer[SAMPLES_PER_FRAME];
        for (int i = 0; i < NUM_AUDIO_CHANNELS; i++) {
            create_next_audio_buffer(audio_buffer + i * (num_audio_samples * 2), num_audio_samples);
        }

        float master_vol = CVarGetInteger("gSettings.Volume.Master", 100) / 100.0f;

        for (u32 i = 0; i < sample_count; i++) {
            audio_buffer[i] = static_cast<s16>(audio_buffer[i] * master_vol);
        }

        ModSound::Mix(audio_buffer, stereo_frames, master_vol * music_vol, master_vol * sfx_vol);
        ModAudio_MixInto(audio_buffer, stereo_frames);

        AudioPlayerPlayFrame(reinterpret_cast<u8*>(audio_buffer), sample_count * sizeof(*audio_buffer));

        audio.processing = false;
        audio.cv_from_thread.notify_one();
    }
}

void GameEngine::StartAudioFrame() {
    {
        std::unique_lock<std::mutex> Lock(audio.mutex);
        audio.processing = true;
    }

    audio.cv_to_thread.notify_one();
}

void GameEngine::EndAudioFrame() {
    {
        std::unique_lock<std::mutex> Lock(audio.mutex);
        while (audio.processing) {
            audio.cv_from_thread.wait(Lock);
        }
    }
}

extern "C" void GameEngine_LockAudioThread() {
    audio.mutex.lock();
}

extern "C" void GameEngine_UnlockAudioThread() {
    audio.mutex.unlock();
}

void GameEngine::AudioInit() {
    const auto resourceMgr = ShipCompat::GetResourceManager();
    resourceMgr->LoadResources("sound");
    const auto banksFiles = resourceMgr->GetArchiveManager()->ListFiles("sound/banks/*");
    const auto sequences_files = resourceMgr->GetArchiveManager()->ListFiles("sound/sequences/*");

    Instance->sequenceTable.resize(512);
    Instance->audioSequenceTable.resize(512);
    Instance->banksTable.resize(512);

    for (auto& bank : *banksFiles) {
        auto path = "__OTR__" + bank;
        const auto ctl = static_cast<CtlEntry*>(ResourceGetDataByName(path.c_str()));
        this->bankMapTable[bank] = ctl->bankId;
    }

    for (auto& sequence : *sequences_files) {
        if (sequence.find(".") != std::string::npos) {
            continue;
        }
        auto path = "__OTR__" + sequence;
        auto seq = static_cast<AudioSequenceData*>(ResourceGetDataByName(path.c_str()));
        Instance->sequenceTable[seq->id] = path;
    }

    if (!audio.running) {
        audio.running = true;
        audio.thread = std::thread(HandleAudioThread);
    }
}

void GameEngine::AudioExit() {
    {
        std::unique_lock lock(audio.mutex);
        audio.running = false;
    }
    audio.cv_to_thread.notify_all();

    // Wait until the audio thread quit
    audio.thread.join();
}

void GameEngine::LoadDictionary() {
    this->dictionary = static_cast<std::unordered_map<std::string, std::vector<uint8_t>>*>(
        ResourceGetDataByName("__OTR__texts/strings/global"));
}

void GameEngine::LoadPlayerAnims() {
    auto resourceMgr = ShipCompat::GetResourceManager();
    auto archiveMgr = resourceMgr->GetArchiveManager();
    auto anims = archiveMgr->ListFiles("assets/anims/*");
    this->animationsTable.resize(anims->size());

    for (auto& anim : *anims) {
        const auto id = std::stoi(anim.substr(anim.find('_') + 1, anim.length()), nullptr, 16);
        this->animationsTable[id] = static_cast<Animation*>(ResourceGetDataByName(anim.c_str()));
    }
}

uint8_t GameEngine::GetBankIdByName(const std::string& name) {
    if (Instance->bankMapTable.contains(name)) {
        return Instance->bankMapTable[name];
    }
    return 0;
}

// The ROM CRC in the sm64.o2r "version" file is byte-swapped in archives from older Torch
// builds and stored as-is in newer ones, so both orders exist in the wild. Accept either so
// an existing archive keeps working after an update.
static uint32_t ResolveGameVersion() {
    const auto versions = ShipCompat::GetResourceManager()->GetArchiveManager()->GetGameVersions();
    if (versions.empty()) {
        return 0;
    }
    const uint32_t raw = versions[0];
    if (raw == GAME_VERSION_US || raw == GAME_VERSION_JP) {
        return raw;
    }
    return BSWAP32(raw);
}

uint32_t GameEngine::GetGameVersion() {
    return ResolveGameVersion();
}

void GameEngine::RunCommands(Gfx* commands, const std::vector<FrameInterpolationResult>& replacements,
                             [[maybe_unused]] OwnedGraphicsFrame* ownedFrame) {
    auto wnd = std::dynamic_pointer_cast<Fast::Fast3dWindow>(ShipCompat::GetWindow());

    if (wnd == nullptr) {
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(ENABLE_SCRIPTING)
        if (sCcmDoorReadinessEnabled || sCcmBobombReadinessEnabled) {
            ShipCompat::GetResourceManager()->CloseCcmTextureReadiness("draw_unavailable");
        }
#endif
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
        PhaseWitnessMark(PhaseNoWindow, 0, 0);
#endif
        return;
    }

    auto interpreter = wnd->GetInterpreterWeak().lock().get();

#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
    const bool publishGameplayViewport = UseOwnedGraphicsFrames();
#endif

    // Process window events for resize, mouse, keyboard events
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
    PhaseWitnessMark(PhaseEventsBegin, 0, 0);
#endif
    wnd->HandleEvents();
#ifdef __IOS__
    if (!IsIPadActive()) {
        return;
    }
#endif
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(ENABLE_SCRIPTING)
    if (((sStarPrefetchRoute != StarPrefetchRoute::Idle && sStarPrefetchRoute != StarPrefetchRoute::Retired) ||
         (sBobIngressRoute != StarPrefetchRoute::Idle && sBobIngressRoute != StarPrefetchRoute::Retired)) &&
        CVarGetInteger("gEnhancements.Graphics.AsyncTextureLoad", 0)) {
        RetireStarTexturePrefetch("async_textures");
        RetireBobIngressTexturePrefetch();
    }
#endif
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
    PhaseWitnessMark(PhaseEventsEnd, 0, 0);
#endif

#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(ENABLE_SCRIPTING)
    auto prefetch = sCcmTexturePrefetchEnabled && gCurrLevelNum == LEVEL_CCM &&
                            gCurrAreaIndex == 1 && replacements.size() == 2
                        ? ShipCompat::GetResourceManager()
                        : nullptr;
    if (prefetch) {
        uint32_t push = 0;
#if !defined(GHOSTSHIP_SWITCH_TRACE)
        if (gPhaseWitnessEnabled) {
            push = gPhaseWitnessPush;
        }
#endif
        if (!prefetch->BeginCcmTexturePrefetchDraw(gCurrentArea && gCurrentArea->index == 1, push)) {
            prefetch.reset();
        }
    } else if (sCcmDoorReadinessEnabled || sCcmBobombReadinessEnabled) {
        ShipCompat::GetResourceManager()->CloseCcmTextureReadiness("draw_ineligible");
    }
    bool completedCcmDraw = true;
    auto* renderer = interpreter->GetCurrentRenderingAPI();
    if (std::string_view(renderer->GetName()) == "deko3d") {
        static_cast<Fast::GfxRenderingAPIDeko3d*>(renderer)->BeginPreparedTextureGroup();
    }
#endif
    interpreter->mInterpolationIndex = 0;
    for (const auto& r : replacements) {
#ifdef GHOSTSHIP_SWITCH_TRACE
        SwitchTraceSetKeyFrame(r.isKeyFrame);
#endif
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
        if (gPhaseWitnessEnabled) {
            gPhaseWitnessSlot = static_cast<uint16_t>(interpreter->mInterpolationIndex);
            PhaseWitnessRecord(PhaseSlotBegin, 0, 0);
        }
#endif
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
        if (ownedFrame) {
            ++ownedFrame->attempted;
            ownedFrame->matrices += r.mtx.size();
            ownedFrame->displayLists += r.dl.size();
        }
#endif
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(ENABLE_SCRIPTING)
        if (prefetch && (sCcmDoorReadinessEnabled || sCcmBobombReadinessEnabled)) {
            prefetch->SetCcmDoorReadinessSlot(interpreter->mInterpolationIndex);
        }
#endif
        [[maybe_unused]] const bool rendered = wnd->DrawAndRunGraphicsCommands(commands, r.mtx, r.dl);
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
        // A successful draw passed the readiness and visibility checks and ran StartFrame.
        if (publishGameplayViewport && rendered) {
            PublishGameplayViewport(*wnd, *interpreter, GameplayViewportSource::Draw, gPhaseWitnessPush,
                                    static_cast<uint16_t>(interpreter->mInterpolationIndex));
        }
#endif
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(ENABLE_SCRIPTING)
        completedCcmDraw &= rendered;
        if (rendered && r.isKeyFrame) {
            if (sBobIngressRoute == StarPrefetchRoute::Course) {
                RetireBobIngressTexturePrefetch();
            } else if (sBobIngressRoute == StarPrefetchRoute::Selector || sBobIngressRoute == StarPrefetchRoute::Transit) {
                ShipCompat::GetResourceManager()->AdvanceBobIngressTexturePrefetch();
            }
        }
#endif
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
        if (ownedFrame && rendered) {
            ++ownedFrame->rendered;
            ownedFrame->renderedOwnedSnow |= r.usedOwnedSnowSource;
        }
#endif
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
        if (gPhaseWitnessEnabled) {
            PhaseWitnessRecord(PhaseSlotEnd, rendered, 0);
        }
        gPhaseWitnessSlot = PhaseNoSlot;
#endif
        interpreter->mInterpolationIndex++;
    }

#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(ENABLE_SCRIPTING)
    if (prefetch) {
        prefetch->EndCcmTexturePrefetchDraw(completedCcmDraw);
    }
#endif

    bool curAltAssets = Port_FeatureInt("graphics.alt_assets", 0);
    if (prevAltAssets != curAltAssets) {
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(ENABLE_SCRIPTING)
        RetireStarTexturePrefetch("alternate_assets_changed");
        RetireBobIngressTexturePrefetch();
        if (sCcmTexturePrefetchEnabled) {
            ShipCompat::GetResourceManager()->ExpireCcmTexturePrefetch("assets_changed");
        }
#endif
        prevAltAssets = curAltAssets;
        ShipCompat::GetResourceManager()->SetAltAssetsEnabled(curAltAssets);
        // Vanilla and HD are cached under distinct explicit paths (see AcquireDrawTexture), so
        // toggling needs no resource-cache purge — purging here freed/dirtied audio/soundfont
        // resources the engine holds raw pointers into and crashed. Just drop the GPU texture
        // cache + the interpreter's texture futures (via gfx_texture_cache_clear ->
        // TextureCacheClear) so the next frame re-resolves which path to draw.
        gfx_texture_cache_clear();
    }
}

namespace {
int sLastScheduledFps;
}

GraphicsFrameSchedule::GraphicsFrameSchedule(Gfx* commands) : GraphicsFrameSchedule(commands, nullptr) {
}

#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
GraphicsFrameSchedule::GraphicsFrameSchedule(OwnedGraphicsFrame& ownedFrame)
    : GraphicsFrameSchedule(ownedFrame.commands, &ownedFrame) {
}
#endif

GraphicsFrameSchedule::GraphicsFrameSchedule(Gfx* commands, [[maybe_unused]] OwnedGraphicsFrame* ownedFrame)
    : mCommands(commands), mOwnedFrame(ownedFrame) {
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
    if (gPhaseWitnessEnabled) {
        PhaseWitnessBeginSchedule();
    }
#endif
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D)
    static const bool interpolationArenaEnabled = [] {
        if (FILE* marker = std::fopen("./fast3d-interpolation-result-arena.on", "r")) {
            std::fclose(marker);
            return true;
        }
        return false;
    }();
    static InterpolationResultArena::Scratch interpolationScratch;
    static_assert(std::is_nothrow_move_constructible_v<FrameInterpolationResult>);
#endif
    mWindow = std::dynamic_pointer_cast<Fast::Fast3dWindow>(ShipCompat::GetWindow());

    const int target_fps = GameEngine::GetInterpolationFPS();
    static int time;
    constexpr int original_fps = 60 / 2;
    mScheduledFps = std::max(target_fps, original_fps);

    if (sLastScheduledFps != mScheduledFps) {
        time = 0;
    }

    const int next_original_frame = mScheduledFps;
    while (time + original_fps <= next_original_frame) {
        time += original_fps;
        if (time != next_original_frame) {
#ifdef GHOSTSHIP_SWITCH_TRACE
            const SwitchTraceSpan interpolating("interp_begin", "interp_end", time, next_original_frame);
#endif
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
            PhaseWitnessMark(PhaseInterpBegin, time, next_original_frame);
#endif
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D)
            auto* scratch = interpolationArenaEnabled ? &interpolationScratch : nullptr;
#ifndef GHOSTSHIP_SWITCH_TRACE
            if (ownedFrame) {
                scratch = &ownedFrame->interpolation;
                ++ownedFrame->midpoint;
            }
#endif
            if (scratch && !mArena) {
                mArena.emplace(*scratch);
            }
            std::pmr::monotonic_buffer_resource* snowResource = nullptr;
            const OwnedSnowInterpolationSource* snowSource = nullptr;
#ifndef GHOSTSHIP_SWITCH_TRACE
            if (ownedFrame) {
                snowResource = &mArena->OwnedResource();
                snowSource = ownedFrame->snowSource;
            }
#endif
            auto* resource = mArena ? mArena->Resource() : std::pmr::get_default_resource();
            mSlots.push_back(
                FrameInterpolation_Interpolate((float)time / next_original_frame, resource, snowResource, snowSource));
#else
            mSlots.push_back(FrameInterpolation_Interpolate((float)time / next_original_frame));
#endif
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
            PhaseWitnessMark(PhaseInterpEnd, time, next_original_frame);
            PhaseWitnessMark(PhaseGeneratedMidpoint, mSlots.size() - 1, 0);
#endif
        } else {
            mSlots.emplace_back(); // No interpolation for key frames
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
            if (ownedFrame) {
                ++ownedFrame->original;
            }
#endif
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
            PhaseWitnessMark(PhaseGeneratedOriginal, mSlots.size() - 1, 0);
#endif
#if defined(GHOSTSHIP_SWITCH_TRACE) || (defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D))
            mSlots.back().isKeyFrame = true;
#endif
        }
    }

    time -= mScheduledFps;

    if (mWindow != nullptr) {
        // Keep the pacing read after generation and before window events.
        mWindowFps = GameEngine::GetInterpolationFPS();
    }
}

void GraphicsFrameSchedule::Consume() {
    if (mConsumed) {
        std::abort();
    }
    mConsumed = true;
    if (mWindow != nullptr) {
        mWindow->SetTargetFps(mWindowFps);
        mWindow->SetMaximumFrameLatency(1);
    }
    GameEngine::RunCommands(mCommands, mSlots, mOwnedFrame);

    sLastScheduledFps = mScheduledFps;
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
    if (gPhaseWitnessEnabled) {
        PhaseWitnessFinishSchedule();
    }
#endif
}

void GameEngine::ProcessGfxCommands(Gfx* commands) {
    GraphicsFrameSchedule(commands).Consume();
}

bool GameEngine::IsAltAssetsEnabled() {
    return prevAltAssets;
}

extern "C" uint32_t GameEngine_GetInterpolatedFPS() {
    return GameEngine::GetInterpolationFPS();
}

extern "C" uint32_t GameEngine_GetSampleRate() {
    auto player = ShipCompat::GetAudio()->GetAudioPlayer();
    if (player == nullptr) {
        return 0;
    }

    if (!player->IsInitialized()) {
        return 0;
    }

    return player->GetSampleRate();
}

extern "C" uint32_t GameEngine_GetSamplesPerFrame() {
    return SAMPLES_PER_FRAME;
}

// End

Fast::Interpreter* GameEngine_GetInterpreter() {
    return static_pointer_cast<Fast::Fast3dWindow>(ShipCompat::GetWindow())->GetInterpreterWeak().lock().get();
}

extern "C" float GameEngine_GetAspectRatio() {
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
    if (HasTickGameplayViewport()) {
        sGameplayAspectGetterRead = true;
        return sTickGameplayViewport.viewport.aspect;
    }
#endif
    auto interpreter = GameEngine_GetInterpreter();
    return interpreter->mCurDimensions.aspect_ratio;
}

extern "C" CtlEntry* GameEngine_LoadBank(const uint8_t bankId) {
    const auto engine = GameEngine::Instance;

    if ((size_t)bankId < engine->banksTable.size() && engine->banksTable[bankId] != nullptr) {
        return engine->banksTable[bankId];
    }

    if (bankId >= engine->bankMapTable.size()) {
        return nullptr;
    }

    for (auto& bank : engine->bankMapTable) {
        if (bank.second == bankId) {
            const auto ctl = static_cast<CtlEntry*>(ResourceGetDataByName(("__OTR__" + bank.first).c_str()));
            engine->banksTable[bankId] = ctl;
            return ctl;
        }
    }
    return nullptr;
}

extern "C" uint8_t GameEngine_IsBankLoaded(const uint8_t bankId) {
    const auto engine = GameEngine::Instance;
    GameEngine_LoadBank(bankId);
    return engine->banksTable[bankId] != nullptr;
}

extern "C" void GameEngine_UnloadBank(const uint8_t bankId) {
    if (bankId == SM64::AudioSequenceFactoryV0::kStreamedBankId) {
        return;
    }

    const auto engine = GameEngine::Instance;
    engine->banksTable[bankId] = nullptr;
}

extern "C" AudioSequenceData* GameEngine_LoadSequence(const uint8_t seqId) {
    auto engine = GameEngine::Instance;

    if (engine->sequenceTable[seqId].empty()) {
        return nullptr;
    }

    if (engine->audioSequenceTable[seqId] != nullptr) {
        return engine->audioSequenceTable[seqId];
    }

    // Restore streamed sequences that were evicted by GameEngine_UnloadSequence.
    auto* streamed = SM64::AudioSequenceFactoryV0::GetStreamedSeqData(seqId);
    if (streamed) {
        engine->audioSequenceTable[seqId] = streamed;
        return streamed;
    }

    auto sequences = static_cast<AudioSequenceData*>(ResourceGetDataByName(engine->sequenceTable[seqId].c_str()));
    engine->audioSequenceTable[seqId] = sequences;
    return sequences;
}

extern "C" uint32_t GameEngine_GetSequenceCount() {
    auto engine = GameEngine::Instance;
    return engine->sequenceTable.size();
}

extern "C" uint8_t GameEngine_IsSequenceLoaded(const uint8_t seqId) {
    return GameEngine_LoadSequence(seqId) != nullptr;
}

extern "C" void GameEngine_UnloadSequence(const uint8_t seqId) {
    const auto engine = GameEngine::Instance;
    engine->audioSequenceTable[seqId] = nullptr;
}

extern "C" uint32_t GameEngine_GetGameVersion() {
    return ResolveGameVersion();
}

extern "C" uint8_t* GameEngine_LoadActName(const uint32_t actId) {
    return static_cast<uint8_t*>(ResourceGetDataByName(StringHelper::Sprintf(gActRoot, actId).c_str()));
}

extern "C" uint8_t* GameEngine_LoadLevelName(const uint32_t courseId) {
    return static_cast<uint8_t*>(ResourceGetDataByName(StringHelper::Sprintf(gCourseRoot, courseId).c_str()));
}

// Yoshi's "It that really you???" typo from the original US text, in the game's charset. Index 1 is the 't'/'s'.
static const uint8_t sYoshiTypo[] = { 0x12, 0x37, 0x9E, 0x37, 0x2B, 0x24, 0x37, 0x9E, 0x35,
                                      0x28, 0x24, 0x2F, 0x2F, 0x3C, 0x9E, 0x3C, 0x32, 0x38 };

static void FixYoshiTypo(DialogEntry* dialog) {
    if (dialog == nullptr || dialog->str == nullptr) {
        return;
    }

    const uint8_t from = Port_FeatureInt("enhancements.fix_yoshi_dialogue_typo", 1) ? 0x37 : 0x36;
    uint8_t pattern[sizeof(sYoshiTypo)];
    memcpy(pattern, sYoshiTypo, sizeof(pattern));
    pattern[1] = from;

    auto str = const_cast<uint8_t*>(dialog->str);
    size_t len = 0;
    while (str[len] != 0xFF) { // DIALOG_CHAR_TERMINATOR
        len++;
    }

    auto it = std::search(str, str + len, pattern, pattern + sizeof(pattern));
    if (it != str + len) {
        it[1] = from == 0x37 ? 0x36 : 0x37;
    }
}

extern "C" DialogEntry* GameEngine_LoadDialog(const uint32_t dialogId) {
    auto dialog =
        static_cast<DialogEntry*>(ResourceGetDataByName(StringHelper::Sprintf(gDialogRoot, dialogId).c_str()));
    FixYoshiTypo(dialog);
    return dialog;
}

extern "C" uint8_t* GameEngine_LoadTranslation(const char* key) {
    const auto engine = GameEngine::Instance;
    const auto dictionary = engine->dictionary;

    assert(dictionary != nullptr);
    assert(dictionary->contains(key));

    return dictionary->at(key).data();
}

extern "C" bool GameEngine_OTRSigCheck(const char* data) {
    return ShipCompat::GetResourceManager()->OtrSignatureCheck(data);
}

extern "C" Animation* GameEngine_LoadAnimation(const uint32_t animId) {
    auto engine = GameEngine::Instance;
    if (animId >= engine->animationsTable.size()) {
        return nullptr;
    }
    return engine->animationsTable[animId];
}

// Gets the width of the main ImGui window
extern "C" uint32_t OTRGetCurrentWidth() {
    return ShipCompat::GetWindow()->GetWidth();
}

// Gets the height of the main ImGui window
extern "C" uint32_t OTRGetCurrentHeight() {
    return ShipCompat::GetWindow()->GetHeight();
}

extern "C" float OTRGetHUDAspectRatio() {
    if (CVarGetInteger("gHUDAspectRatio.Enabled", 0) == 0 || CVarGetInteger("gHUDAspectRatio.X", 0) == 0 ||
        CVarGetInteger("gHUDAspectRatio.Y", 0) == 0) {
        return GameEngine_GetAspectRatio();
    }
    return ((float)CVarGetInteger("gHUDAspectRatio.X", 1) / (float)CVarGetInteger("gHUDAspectRatio.Y", 1));
}

static GameplayViewport GameplayViewportForEdges(float forcedAspect) {
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
    if (HasTickGameplayViewport()) {
        const auto& viewport = sTickGameplayViewport.viewport;
        return { forcedAspect > 0 ? forcedAspect : GameEngine_GetAspectRatio(), viewport.nativeWidth,
                 viewport.nativeHeight };
    }
#endif
    const auto* interpreter = GameEngine_GetInterpreter();
    return { forcedAspect > 0 ? forcedAspect : interpreter->mCurDimensions.aspect_ratio,
             interpreter->mNativeDimensions.width, interpreter->mNativeDimensions.height };
}

extern "C" float OTRGetDimensionFromLeftEdgeForcedAspect(float v, float aspectRatio) {
    const auto viewport = GameplayViewportForEdges(aspectRatio);
    return viewport.nativeWidth / 2 - viewport.nativeHeight / 2 * viewport.aspect + v;
}

extern "C" float OTRGetDimensionFromRightEdgeForcedAspect(float v, float aspectRatio) {
    const auto viewport = GameplayViewportForEdges(aspectRatio);
    return viewport.nativeWidth / 2 + viewport.nativeHeight / 2 * viewport.aspect - v;
}

extern "C" float OTRGetDimensionFromLeftEdge(float v) {
    return OTRGetDimensionFromLeftEdgeForcedAspect(v, 0);
}

extern "C" float OTRGetDimensionFromRightEdge(float v) {
    return OTRGetDimensionFromRightEdgeForcedAspect(v, 0);
}

extern "C" float OTRGetDimensionFromLeftEdgeOverride(float v) {
    return OTRGetDimensionFromLeftEdgeForcedAspect(v, OTRGetHUDAspectRatio());
}

extern "C" float OTRGetDimensionFromRightEdgeOverride(float v) {
    return OTRGetDimensionFromRightEdgeForcedAspect(v, OTRGetHUDAspectRatio());
}

// Gets the width of the current render target area
extern "C" uint32_t OTRGetGameRenderWidth() {
    auto interpreter = GameEngine_GetInterpreter();
    return interpreter->mCurDimensions.width;
}

// Gets the height of the current render target area
extern "C" uint32_t OTRGetGameRenderHeight() {
    auto interpreter = GameEngine_GetInterpreter();
    return interpreter->mCurDimensions.height;
}

extern "C" int16_t OTRGetRectDimensionFromLeftEdge(float v) {
    return ((int)floorf(OTRGetDimensionFromLeftEdge(v)));
}

extern "C" int16_t OTRGetRectDimensionFromRightEdge(float v) {
    return ((int)ceilf(OTRGetDimensionFromRightEdge(v)));
}

extern "C" int16_t OTRGetRectDimensionFromLeftEdgeForcedAspect(float v, float aspectRatio) {
    return ((int)floorf(OTRGetDimensionFromLeftEdgeForcedAspect(v, aspectRatio)));
}

extern "C" int16_t OTRGetRectDimensionFromRightEdgeForcedAspect(float v, float aspectRatio) {
    return ((int)ceilf(OTRGetDimensionFromRightEdgeForcedAspect(v, aspectRatio)));
}

extern "C" int16_t OTRGetRectDimensionFromLeftEdgeOverride(float v) {
    return OTRGetRectDimensionFromLeftEdgeForcedAspect(v, OTRGetHUDAspectRatio());
}

extern "C" int16_t OTRGetRectDimensionFromRightEdgeOverride(float v) {
    return OTRGetRectDimensionFromRightEdgeForcedAspect(v, OTRGetHUDAspectRatio());
}

extern "C" int32_t OTRConvertHUDXToScreenX(int32_t v) {
    auto interpreter = GameEngine_GetInterpreter();
    float gameAspectRatio = interpreter->mCurDimensions.aspect_ratio;
    int32_t gameHeight = interpreter->mCurDimensions.height;
    int32_t gameWidth = interpreter->mCurDimensions.width;
    float hudAspectRatio = 4.0f / 3.0f;
    int32_t hudHeight = gameHeight;
    int32_t hudWidth = hudHeight * hudAspectRatio;
    float hudScreenRatio = (hudWidth / 320.0f);
    float hudCoord = v * hudScreenRatio;
    float gameOffset = (gameWidth - hudWidth) / 2;
    float gameCoord = hudCoord + gameOffset;
    float gameScreenRatio = (320.0f / gameWidth);
    float screenScaledCoord = gameCoord * gameScreenRatio;
    int32_t screenScaledCoordInt = screenScaledCoord;
    return screenScaledCoordInt;
}

std::wstring StringToU16(const std::string& s) {
    std::vector<unsigned long> result;
    size_t i = 0;

    while (i < s.size()) {
        unsigned long uni;
        size_t nbytes = 0;
        bool error = false;
        unsigned char c = s[i++];
        if (c < 0x80) { // ascii
            uni = c;
            nbytes = 0;
        } else if (c == GFXP_HIRAGANA_CHAR) { // Start Hiragana Mode
            uni = c;
            nbytes = 0;
        } else if (c == GFXP_KATAKANA_CHAR) { // Start Katakana Mode
            uni = c;
            nbytes = 0;
        } else if (c <= 0xBF) { // Invalid Characters (Skipped)
            nbytes = 0;
            uni = '\1';
        } else if (c <= 0xDF) {
            uni = c & 0x1F;
            nbytes = 1;
        } else if (c <= 0xEF) {
            uni = c & 0x0F;
            nbytes = 2;
        } else if (c <= 0xF7) {
            uni = c & 0x07;
            nbytes = 3;
        }
        for (size_t j = 0; j < nbytes; ++j) {
            unsigned char c = s[i++];
            uni <<= 6;
            uni += c & 0x3F;
        }
        if (uni != '\1')
            result.push_back(uni);
    }
    std::wstring utf16;
    for (size_t i = 0; i < result.size(); ++i) {
        unsigned long uni = result[i];
        if (uni <= 0xFFFF) {
            utf16 += (wchar_t)uni;
        } else {
            uni -= 0x10000;
            utf16 += (wchar_t)((uni >> 10) + 0xD800);
            utf16 += (wchar_t)((uni & 0x3FF) + 0xDC00);
        }
    }
    return utf16;
}

extern "C" void GameEngine_GfxPrint(const char* str, void* printer, void (*printImpl)(void*, uint8_t)) {
    const std::vector<uint32_t> hira1 = {
        u'を', u'ぁ', u'ぃ', u'ぅ', u'ぇ', u'ぉ', u'ゃ', u'ゅ', u'ょ', u'っ', u'-',  u'あ', u'い',
        u'う', u'え', u'お', u'か', u'き', u'く', u'け', u'こ', u'さ', u'し', u'す', u'せ', u'そ',
    };

    const std::vector<uint32_t> hira2 = {
        u'た', u'ち', u'つ', u'て', u'と', u'な', u'に', u'ぬ', u'ね', u'の', u'は', u'ひ', u'ふ', u'へ', u'ほ', u'ま',
        u'み', u'む', u'め', u'も', u'や', u'ゆ', u'よ', u'ら', u'り', u'る', u'れ', u'ろ', u'わ', u'ん', u'゛', u'゜',
    };

    const std::vector<uint32_t> kata1 = {
        u'ヲ', u'ァ', u'ィ', u'ゥ', u'ェ', u'ォ', u'ャ', u'ュ', u'ョ', u'ッ', u'ー',
    };

    const std::vector<uint32_t> kata2 = {
        u'ア', u'イ', u'ウ', u'エ', u'オ', u'カ', u'キ', u'ク', u'ケ', u'コ', u'サ', u'シ', u'ス', u'セ', u'ソ',
        u'タ', u'チ', u'ツ', u'テ', u'ト', u'ナ', u'ニ', u'ヌ', u'ネ', u'ノ', u'ハ', u'ヒ', u'フ', u'ヘ', u'ホ',
        u'マ', u'ミ', u'ム', u'メ', u'モ', u'ヤ', u'ユ', u'ヨ', u'ラ', u'リ', u'ル', u'レ', u'ロ', u'ワ', u'ン',
    };

    std::wstring wstr = StringToU16(str);
    bool hiraganaMode = false;

    for (const auto& c : wstr) {
        if (c < 0x80) {
            printImpl(printer, c);
        } else if (c == GFXP_HIRAGANA_CHAR) {
            hiraganaMode = true;
        } else if (c == GFXP_KATAKANA_CHAR) {
            hiraganaMode = false;
        } else if (c >= u'｡' && c <= u'ﾟ') { // katakana (hankaku)
            if (hiraganaMode && c >= u'ｦ' && c <= u'ｿ') {
                printImpl(printer, c - 0xFEC0 - 0x20); // Hiragana Mode, Block 1
            } else if (hiraganaMode && c >= u'ﾀ' && c <= u'ﾝ') {
                printImpl(printer, c - 0xFEC0 + 0x20); // Hiragana Mode, Block 2
            } else {
                printImpl(printer, c - 0xFEC0);
            }
        } else if (c == u'　') { // zenkaku space
            printImpl(printer, u' ');
        } else {
            auto it = std::find(hira1.begin(), hira1.end(), c);
            if (it != hira1.end()) { // hiragana block 1
                printImpl(printer, 0x86 + std::distance(hira1.begin(), it));
            }

            auto it2 = std::find(hira2.begin(), hira2.end(), c);
            if (it2 != hira2.end()) { // hiragana block 2
                printImpl(printer, 0xe0 + std::distance(hira2.begin(), it2));
            }

            auto it3 = std::find(kata1.begin(), kata1.end(), c);
            if (it3 != kata1.end()) { // katakana zenkaku block 1
                printImpl(printer, 0xa6 + std::distance(kata1.begin(), it3));
            }

            auto it4 = std::find(kata2.begin(), kata2.end(), c);
            if (it4 != kata2.end()) { // katakana zenkaku block 2
                printImpl(printer, 0xb1 + std::distance(kata2.begin(), it4));
            }
        }
    }
}

extern "C" void* GameEngine_GetExactDataByName(const char* path) {
    auto asset = ShipCompat::GetResourceManager()->LoadResourceProcess(path, true);
    return asset ? static_cast<void*>(asset->GetRawPointer()) : nullptr;
}

extern "C" void* GameEngine_Malloc(size_t size) {
    auto& pool = GameEngine::Instance->memoryPool;

    uint8_t* ptr = static_cast<uint8_t*>(std::malloc(size));

    if (ptr) {
        pool.push_back({ ptr, size });
    }

    return ptr;
}

extern "C" void GameEngine_Free(void* ptr) {
    if (!ptr) {
        return;
    }

    auto& pool = GameEngine::Instance->memoryPool;

    for (size_t i = 0; i < pool.size(); ++i) {
        if (pool[i].addr == ptr) {
            std::free(pool[i].addr);

            if (i != pool.size() - 1) {
                std::swap(pool[i], pool.back());
            }

            pool.pop_back();
            return;
        }
    }
}
