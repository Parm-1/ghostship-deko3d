#include <libultraship.h>
#include "port/ShipCompat.h"

#include "types.h"
#include "Engine.h"
#include <fast/resource/ResourceType.h>
#include <fast/resource/type/DisplayList.h>

#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D)
#include "game/shadow.h"
#if !defined(GHOSTSHIP_SWITCH_TRACE) && !defined(USE_GBI_TRACE)
#include "port/OwnedGraphicsFrame.h"
#include "ship/resource/archive/ArchiveManager.h"
#include <algorithm>
#include <array>
#include <vector>
#include <cstdio>
#endif
#include "ship/resource/Fast3dResourceLoadScope.h"
#endif

std::unordered_map<std::string, std::unordered_map<std::string, std::vector<GfxPatch>>> originalGfx;

// Attention! This is primarily for cosmetics & bug fixes. For things like mods and model replacement you should be
// using OTRs instead (When that is available). Index can be found using the commented out section below.
extern "C" void ResourceMgr_PatchGfxByName(const char* path, const char* patchName, GfxPatch* patches, int patchCount) {
    auto res = std::static_pointer_cast<Fast::DisplayList>(ShipCompat::GetResourceManager()->LoadResource(path));

    // Leaving this here for people attempting to find the correct Dlist index to patch
    /*SPDLOG_INFO("Patching DList: {}", path);
    for (int i = 0; i < res->Instructions.size(); i++) {
        Gfx* gfx = (Gfx*)&res->Instructions[i];
        // Log all commands
        SPDLOG_INFO("index:{} command:{}", i, gfx->words.w0 >> 24);
        // Log only SetPrimColors
        if (gfx->words.w0 >> 24 == G_MTX_OTR) {
            SPDLOG_INFO("index:{} r:{} g:{} b:{} a:{}", i, _SHIFTR(gfx->words.w1, 24, 8), _SHIFTR(gfx->words.w1, 16,
8), _SHIFTR(gfx->words.w1, 8, 8), _SHIFTR(gfx->words.w1, 0, 8));
        }
    }
    SPDLOG_INFO("End of DList: {}", path);*/

    // Index refers to individual gfx words, which are half the size on 32-bit
    // if (sizeof(uintptr_t) < 8) {
    // index /= 2;
    // }

    // Do not patch custom assets as they most likely do not have the same instructions as authentic assets
    if (res->GetInitData()->IsCustom) {
        return;
    }

    for (int i = 0; i < patchCount; i++) {
        GfxPatch patch = patches[i];

        // Store original gfx if not already stored
        if (originalGfx.find(path) == originalGfx.end() ||
            originalGfx[path].find(patchName) == originalGfx[path].end()) {
            originalGfx[path][patchName] = {};
            Gfx originalGfxCmd = res->Instructions[patch.index];
            GfxPatch originalPatch = { patch.index, originalGfxCmd };
            originalGfx[path][patchName].push_back(originalPatch);
        }
        // Apply patch
        res->Instructions[patch.index] = patch.instruction;
    }
}

#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D)
namespace {
std::shared_ptr<Ship::IResource> LoadShadowDisplayList(const char* imgData) {
    auto manager = ShipCompat::GetResourceManager();
    // The caller verified the first signature. Keep empty and repeated
    // signatures on the original recursive normalization path.
    constexpr size_t signatureSize = sizeof("__OTR__") - 1;
    const char* path = imgData + signatureSize;
    if (*path != '\0' && !manager->OtrSignatureCheck(path)) {
        Ship::Fast3dResourceLoadScope scope;
        return manager->LoadResource(path);
    }
    return manager->LoadResource(imgData);
}
} // namespace

template <bool Shadow>
static void EmitDisplayList(Gfx* pkt, Gfx* dl) {
#else
extern "C" void gSPDisplayList(Gfx* pkt, Gfx* dl) {
#endif
    char* imgData = (char*)dl;

    if (GameEngine_OTRSigCheck(imgData) == 1) {
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D)
        auto resource = Shadow ? LoadShadowDisplayList(imgData)
                               : ShipCompat::GetResourceManager()->LoadResource(imgData);
#else
        auto resource = ShipCompat::GetResourceManager()->LoadResource(imgData);
#endif
        auto res = std::static_pointer_cast<Fast::DisplayList>(resource);
        dl = &res->Instructions[0];
#ifdef USE_GBI_TRACE
        // printf("DisplayList: %s\n", imgData);
        for (int i = 0; i < res->Instructions.size(); i++) {
            auto gfx = &res->Instructions[i];
            gfx->words.trace.file = imgData;
            gfx->words.trace.idx = i;
            gfx->words.trace.valid = 0xB00B;
        }
#endif
    }

    __gSPDisplayList(pkt, dl);
}

#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D)
extern "C" void gSPDisplayList(Gfx* pkt, Gfx* dl) {
    EmitDisplayList<false>(pkt, dl);
}

#if !defined(GHOSTSHIP_SWITCH_TRACE) && !defined(USE_GBI_TRACE)
namespace {
struct ShadowSelection {
    struct Entry {
        Gfx* name = nullptr;
        std::shared_ptr<Fast::DisplayList> owner;
    };
    std::array<Entry, 5> entries;
    const Ship::ResourceManager* manager = nullptr;
    const Ship::ArchiveManager* archive = nullptr;
    uint64_t mapping = 0;
    uint64_t epoch = 0;
    bool alternate = false;
};

ShadowSelection sShadowSelection;
std::array<std::vector<std::shared_ptr<Fast::DisplayList>>, 2> sBankShadowOwners;
std::vector<std::shared_ptr<Fast::DisplayList>>* sShadowScene = nullptr;
Ship::ResourceManager* sShadowManager = nullptr;
} // namespace

extern "C" void RetireOwnedShadowBank(int bank) {
    sBankShadowOwners[bank].clear();
}

extern "C" void BeginOwnedShadowScene(int bank) {
    static const bool enabled = [] {
        if (auto* marker = std::fopen("./fast3d-shadow-grouped.on", "rb")) {
            std::fclose(marker);
            return true;
        }
        return false;
    }();
    if (!enabled || bank < 0 || bank >= static_cast<int>(sBankShadowOwners.size())) {
        return;
    }
    const auto manager = ShipCompat::GetResourceManager();
    const auto archive = manager->GetArchiveManager();
    const auto mapping = archive->GetMappingRevision();
    const auto epoch = manager->GetFast3dResourceEpoch();
    const auto alternate = manager->IsAltAssetsEnabled();
    auto& selection = sShadowSelection;
    if (selection.manager != manager.get() || selection.archive != archive.get() ||
        selection.mapping != mapping || selection.epoch != epoch || selection.alternate != alternate) {
        selection = {};
        selection.manager = manager.get();
        selection.archive = archive.get();
        selection.mapping = mapping;
        selection.epoch = epoch;
        selection.alternate = alternate;
    }
    sShadowScene = &sBankShadowOwners[bank];
    sShadowManager = manager.get();
}

extern "C" void EndOwnedShadowScene() {
    sShadowScene = nullptr;
    sShadowManager = nullptr;
}

static bool EmitOwnedShadowDisplayList(Gfx* packet, Gfx* namedList) {
    if (!sShadowScene) {
        return false;
    }
    auto& selection = sShadowSelection;
    // Worker cache publication can happen during scene construction. Every hit
    // must still name the same cache epoch and have a clean live owner.
    if (selection.epoch != sShadowManager->GetFast3dResourceEpoch()) {
        selection.entries = {};
        selection.epoch = sShadowManager->GetFast3dResourceEpoch();
    }
    const auto epoch = selection.epoch;
    auto available = selection.entries.end();
    for (auto it = selection.entries.begin(); it != selection.entries.end(); ++it) {
        if (it->name == namedList) {
            if (it->owner && !it->owner->IsDirty() && !it->owner->Instructions.empty() &&
                selection.epoch == sShadowManager->GetFast3dResourceEpoch()) {
                const auto& owner = it->owner;
                if (std::find(sShadowScene->begin(), sShadowScene->end(), owner) == sShadowScene->end()) {
                    sShadowScene->push_back(owner);
                }
                __gSPDisplayList(packet, owner->Instructions.data());
                return true;
            }
            available = it;
            break;
        }
        if (available == selection.entries.end() && it->name == nullptr) {
            available = it;
        }
    }

    const auto name = reinterpret_cast<const char*>(namedList);
    if (!GameEngine_OTRSigCheck(name)) {
        return false;
    }
    auto owner = std::dynamic_pointer_cast<Fast::DisplayList>(LoadShadowDisplayList(name));
    if (!owner || owner->Instructions.empty()) {
        return false;
    }
    if (available != selection.entries.end() && epoch == sShadowManager->GetFast3dResourceEpoch()) {
        *available = {namedList, owner};
    }
    if (std::find(sShadowScene->begin(), sShadowScene->end(), owner) == sShadowScene->end()) {
        sShadowScene->push_back(owner);
    }
    __gSPDisplayList(packet, owner->Instructions.data());
    return true;
}
#endif

extern "C" void gSPShadowDisplayList(Gfx* pkt, Gfx* dl) {
#if !defined(GHOSTSHIP_SWITCH_TRACE) && !defined(USE_GBI_TRACE)
    if (EmitOwnedShadowDisplayList(pkt, dl)) {
        return;
    }
#endif
    EmitDisplayList<true>(pkt, dl);
}

#endif

extern "C" void gSPVertex(Gfx* pkt, uintptr_t v, int n, int v0) {

    if (GameEngine_OTRSigCheck((char*)v) == 1) {
        v = (uintptr_t)ResourceGetDataByName((char*)v);
    }

    __gSPVertex(pkt, v, n, v0);
}

extern "C" void gSPInvalidateTexCache(Gfx* pkt, uintptr_t texAddr) {
    char* imgData = (char*)texAddr;

    if (texAddr != 0 && GameEngine_OTRSigCheck(imgData)) {
        auto res = ShipCompat::GetResourceManager()->LoadResource(imgData);

        if (res->GetInitData()->Type == (uint32_t)Fast::ResourceType::DisplayList)
            texAddr = (uintptr_t) & ((std::static_pointer_cast<Fast::DisplayList>(res))->Instructions[0]);
        else {
            texAddr = (uintptr_t)res->GetRawPointer();
        }
    }
    __gSPInvalidateTexCache(pkt, texAddr);
}

extern "C" uint8_t ResourceMgr_FileExists(const char* filePath) {
    std::string path = filePath;
    if (path.substr(0, 7) == "__OTR__") {
        path = path.substr(7);
    }

    // return ExtensionCache.contains(path);
    return 1;
}