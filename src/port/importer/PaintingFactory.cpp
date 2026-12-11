#include "PaintingFactory.h"
#include "ResourceUtil.h"
#include "port/importer/types/Painting.h"

#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(ENABLE_SCRIPTING)
#include <cstdio>
#include <string_view>
#include <zlib.h>
#include "spdlog/spdlog.h"

namespace {

struct StockPainting {
    std::string_view name;
    uint32_t paintingCrc;
    uint32_t arrayCrc;
};

// Exported stock paintings whose ordinary display list uses the same images
// as the ripple array. DDD and HMC have different ripple images.
constexpr StockPainting kStockPaintings[] = {
    { "bob_painting", 0x6a32500f, 0x7ed4a05e },
    { "ccm_painting", 0xbe5f7358, 0x41e7e2c0 },
    { "jrb_painting", 0xc0a46f51, 0x0ae3f620 },
    { "lll_painting", 0x030edba1, 0x792223c2 },
    { "sl_painting", 0xfffd7eb4, 0x5d1b0a9e },
    { "ssl_painting", 0x7299e836, 0x145d5d27 },
    { "thi_huge_painting", 0x267004d4, 0xa44f0627 },
    { "thi_tiny_painting", 0xf878c704, 0xa44f0627 },
    { "ttc_painting", 0xc6f682e7, 0xbaf1ad20 },
    { "ttm_painting", 0xa43b6e14, 0x9f17e976 },
    { "wdw_painting", 0xebb7dc8f, 0x8a16a63c },
    { "wf_painting", 0x48c2f9f2, 0x24ba563b },
};

bool MatchesStockBytes(const std::shared_ptr<Ship::File>& file, size_t size, uint32_t expected) {
    return file && file->Buffer && file->Buffer->size() == size &&
           crc32(0, reinterpret_cast<const Bytef*>(file->Buffer->data()), size) == expected;
}

bool CanDeferArray(const std::shared_ptr<Ship::File>& painting, const Ship::ResourceInitData& initData,
                   const std::string& path) {
    constexpr std::string_view prefix = "levels/castle_inside/";
    const std::string_view name = initData.Path;
    if (initData.IsCustom || !name.starts_with(prefix) ||
        !std::string_view(path).starts_with("levels/castle_inside/inside_castle_seg7_painting_textures_")) {
        return false;
    }
    for (const auto& row : kStockPaintings) {
        if (name.substr(prefix.size()) != row.name || !MatchesStockBytes(painting, 197, row.paintingCrc)) {
            continue;
        }
        const auto manager = ShipCompat::GetResourceManager();
        const auto archives = manager->GetArchiveManager();
        const std::string alternate = "alt/" + path;
        if (archives->HashToString(ResourceGetCrcByName(alternate.c_str()))) {
            return false;
        }
        const auto arrayArchive = archives->GetArchiveFromFile(path);
        if (!arrayArchive || arrayArchive->LoadFile(path + ".meta")) {
            return false;
        }
        return MatchesStockBytes(arrayArchive->LoadFile(path), 84, row.arrayCrc);
    }
    return false;
}

} // namespace
#endif

std::shared_ptr<Ship::IResource>
SM64::PaintingFactoryV0::ReadResource(std::shared_ptr<Ship::File> file,
                                      std::shared_ptr<Ship::ResourceInitData> initData) {
    if (!FileHasValidFormatAndReader(file, initData)) {
        return nullptr;
    }

    std::shared_ptr<Painting> painting = std::make_shared<Painting>(initData);
    auto reader = std::get<std::shared_ptr<Ship::BinaryReader>>(file->Reader);

    painting->mData.id = reader->ReadInt16();
    painting->mData.imageCount = reader->ReadInt8();
    painting->mData.textureType = reader->ReadInt8();
    painting->mData.lastFloor = reader->ReadInt8();
    painting->mData.currFloor = reader->ReadInt8();
    painting->mData.floorEntered = reader->ReadInt8();
    painting->mData.state = reader->ReadInt8();
    painting->mData.pitch = reader->ReadFloat();
    painting->mData.yaw = reader->ReadFloat();
    painting->mData.posX = reader->ReadFloat();
    painting->mData.posY = reader->ReadFloat();
    painting->mData.posZ = reader->ReadFloat();
    painting->mData.currRippleMag = reader->ReadFloat();
    painting->mData.passiveRippleMag = reader->ReadFloat();
    painting->mData.entryRippleMag = reader->ReadFloat();
    painting->mData.rippleDecay = reader->ReadFloat();
    painting->mData.passiveRippleDecay = reader->ReadFloat();
    painting->mData.entryRippleDecay = reader->ReadFloat();
    painting->mData.currRippleRate = reader->ReadFloat();
    painting->mData.passiveRippleRate = reader->ReadFloat();
    painting->mData.entryRippleRate = reader->ReadFloat();
    painting->mData.dispersionFactor = reader->ReadFloat();
    painting->mData.passiveDispersionFactor = reader->ReadFloat();
    painting->mData.entryDispersionFactor = reader->ReadFloat();
    painting->mData.rippleTimer = reader->ReadFloat();
    painting->mData.rippleX = reader->ReadFloat();
    painting->mData.rippleY = reader->ReadFloat();
    painting->mData.normalDisplayList = LoadChild<void*>(reader->ReadUInt64());
    painting->mData.textureMaps = LoadChild<int16_t**>(reader->ReadUInt64());
    const auto textureArrayHash = reader->ReadUInt64();
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(ENABLE_SCRIPTING)
    // The normal display list and the rippling mesh use the same textures for
    // these paintings. HMC and DDD have separate normal and ripple textures.
    static const bool deferTextureArray = [] {
        if (auto* marker = std::fopen("./castle-deferred-painting-textures.on", "rb")) {
            std::fclose(marker);
            return true;
        }
        return false;
    }();
    const char* name = deferTextureArray ? ResourceGetNameByCrc(textureArrayHash) : nullptr;
    if (name && CanDeferArray(file, *initData, name)) {
        painting->mTextureArrayPath = "__OTR__";
        painting->mTextureArrayPath += name;
        painting->mData.textureArray = reinterpret_cast<uint8_t**>(painting->mTextureArrayPath.data());
        if (initData->Path == "levels/castle_inside/bob_painting") {
            SPDLOG_INFO("Castle painting ripple texture array deferred: {}", name);
        }
    } else
#endif
    {
        painting->mData.textureArray = LoadChild<uint8_t**>(textureArrayHash);
    }
    painting->mData.textureWidth = reader->ReadInt16();
    painting->mData.textureHeight = reader->ReadInt16();
    painting->mData.rippleDisplayList = LoadChild<void*>(reader->ReadUInt64());
    painting->mData.rippleTrigger = reader->ReadInt8();
    painting->mData.alpha = reader->ReadUByte();
    painting->mData.marioWasUnder = reader->ReadInt8();
    painting->mData.marioIsUnder = reader->ReadInt8();
    painting->mData.marioWentUnder = reader->ReadInt8();
    painting->mData.size = reader->ReadFloat();

    return painting;
}