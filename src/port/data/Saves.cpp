#include "Saves.h"

#include "sm64.h"
#include "port/ShipInit.hpp"
#include "port/data/SaveConversion.h"
#include "port/romhack/Romhack.h"
#include "port/data/SaveModData.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>

#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D)
#include <algorithm>
#include <array>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>
#endif
namespace fs = std::filesystem;

extern "C" struct SaveBuffer gSaveBuffer;

// Resolved on first use rather than at load time. On Android the app directory
// comes from SDL_AndroidGetExternalStoragePath(), which calls into Java — and a
// global constructor runs at dlopen, before SDL's JNI is set up, so asking then
// aborts the process with "CallStaticObjectMethod received NULL jclass".
// A romhack keeps its saves in saves/~romhacks/<stem>/, apart from the base game's and other romhacks'. The
// romhack is mounted before anything saves, and switching it needs a restart, so the path never changes.
static const fs::path& SavesPath() {
    static const fs::path path = [] {
        fs::path saves = fs::path(Ship::Context::GetPathRelativeToAppDirectory("saves", "sm64"));
#ifdef __ANDROID__
        if (const char* dir = std::getenv("GHOSTSHIP_SAVES_DIR"); dir != nullptr && dir[0] != '\0') {
            saves = fs::path(dir);
        }
#endif
        if (Romhack_IsActive()) {
            saves = saves / Romhack::kFolder / Romhack::ActiveStem();
        }
        return saves;
    }();
    return path;
}

static void Init() {
    // Create saves directory if it doesn't exist
    if (!fs::exists(SavesPath())) {
        fs::create_directories(SavesPath());
    }
}

namespace {

void WriteAchievements(int32_t fileIndex, const json& snapshot) {
    const fs::path path = SavesPath() / ("save_" + std::to_string(fileIndex) + ".json");
    std::ifstream in(path);
    if (!in.is_open()) {
        return;
    }

    json document;
    in >> document;
    in.close();
    document["shipSaveData"]["achievementSaveData"] = snapshot;
    // Serialize before opening the save for writing.
    const std::string contents = document.dump(1);
    std::ofstream out(path);
    out.exceptions(std::ios::failbit | std::ios::badbit);
    out << contents;
    out.close();
}

void WriteAchievementsSafely(int32_t fileIndex, const json& snapshot) {
    try {
        WriteAchievements(fileIndex, snapshot);
    } catch (const std::exception& error) {
        SPDLOG_ERROR("Failed to persist achievements for save slot {}: {}", fileIndex, error.what());
    }
}

#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D)
struct AchievementSnapshot {
    bool cheated;
    int32_t capStars;
    int32_t coins;
    std::vector<std::pair<std::string, int32_t>> entries;

    explicit AchievementSnapshot(const AchievementSaveData& data)
        : cheated(data.cheated), capStars(data.capStars), coins(data.coins) {
        entries.reserve(std::size(data.entries));
        for (const auto& entry : data.entries) {
            if (entry.id != nullptr) {
                entries.emplace_back(entry.id, entry.progress);
            }
        }
    }

    json Serialize() const {
        json progress = json::array();
        for (const auto& [id, count] : entries) {
            progress.push_back({{"id", id}, {"progress", count}});
        }
        return {{"cheated", cheated}, {"capStars", capStars}, {"coins", coins}, {"entries", std::move(progress)}};
    }
};

// The game thread owns the live save. This worker receives only owned
// snapshots and merges them into the last committed slot on disk.
class AchievementSaveWriter {
  public:
    AchievementSaveWriter() : worker([this] { Run(); }) {
    }

    ~AchievementSaveWriter() {
        {
            std::lock_guard lock(mutex);
            stopping = true;
        }
        changed.notify_all();
        worker.join();
    }

    void Enqueue(int32_t fileIndex, AchievementSnapshot snapshot) {
        {
            std::lock_guard lock(mutex);
            pending[fileIndex] = std::move(snapshot);
        }
        changed.notify_all();
    }

    void Flush() {
        std::unique_lock lock(mutex);
        changed.wait(lock, [this] { return !writing && !HasPending(); });
    }

  private:
    bool HasPending() const {
        return std::any_of(pending.begin(), pending.end(), [](const auto& item) { return item.has_value(); });
    }

    void Run() {
        std::unique_lock lock(mutex);
        while (true) {
            changed.wait(lock, [this] { return stopping || HasPending(); });
            if (!HasPending()) {
                return;
            }
            const auto next = std::find_if(pending.begin(), pending.end(), [](const auto& item) {
                return item.has_value();
            });
            const auto fileIndex = static_cast<int32_t>(next - pending.begin());
            AchievementSnapshot snapshot = std::move(**next);
            next->reset();
            writing = true;
            lock.unlock();
            try {
                WriteAchievements(fileIndex, snapshot.Serialize());
            } catch (const std::exception& error) {
                SPDLOG_ERROR("Failed to persist achievements for save slot {}: {}", fileIndex, error.what());
            }
            lock.lock();
            writing = false;
            changed.notify_all();
        }
    }

    std::mutex mutex;
    std::condition_variable changed;
    std::array<std::optional<AchievementSnapshot>, NUM_SAVE_FILES> pending;
    bool writing = false;
    bool stopping = false;
    std::thread worker;
};

AchievementSaveWriter* AchievementWrites() {
    static const auto writer = []() -> std::unique_ptr<AchievementSaveWriter> {
        try {
            return std::make_unique<AchievementSaveWriter>();
        } catch (const std::system_error& error) {
            SPDLOG_WARN("Could not start achievement save worker: {}", error.what());
            return {};
        }
    }();
    return writer.get();
}
#endif

} // namespace

extern "C" {
void RestoreMainMenuData(int32_t srcSlot) {
    int32_t destSlot = srcSlot ^ 1;

    bcopy(&gSaveBuffer.menuData[srcSlot], &gSaveBuffer.menuData[destSlot], sizeof(gSaveBuffer.menuData[destSlot]));
}

void RestoreSaveFileData(int32_t fileIndex, int32_t srcSlot) {
    int32_t destSlot = srcSlot ^ 1;

    bcopy(&gSaveBuffer.files[fileIndex][srcSlot], &gSaveBuffer.files[fileIndex][destSlot],
          sizeof(gSaveBuffer.files[fileIndex][destSlot]));
}

void SaveFileDoSave(int32_t fileIndex) {
    // An earlier unlock must finish before this authoritative slot rewrite.
    SaveFileFinishAchievementWrites();
    std::ofstream file(SavesPath() / ("save_" + std::to_string(fileIndex) + ".json"), std::ios::out);
    if (!file.is_open()) {
        return;
    }

    json j = gSaveBuffer.files[fileIndex][0];
    j["mods"] = SaveModData::Commit(fileIndex);
    file << j.dump(1);
    file.close();
    if (file) {
        // Game Over restores slot 1. The JSON path returns before the EEPROM backup copy.
        RestoreSaveFileData(fileIndex, 0);
    }
}

void SaveFileSaveAchievements(int32_t fileIndex) {
    if (fileIndex < 0 || fileIndex >= NUM_SAVE_FILES) {
        return;
    }
    const auto& data = gSaveBuffer.files[fileIndex][0].shipSaveData.achievementSaveData;
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D)
    if (auto* writer = AchievementWrites()) {
        writer->Enqueue(fileIndex, AchievementSnapshot(data));
        return;
    }
#endif
    WriteAchievementsSafely(fileIndex, data);
}

void SaveFileFinishAchievementWrites(void) {
#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D)
    if (auto* writer = AchievementWrites()) {
        writer->Flush();
    }
#endif
}

// default.sav is the base game's, so a romhack never migrates it into its own saves.
bool ShouldLoadOldSaveFile(void) {
    return !Romhack_IsActive() && fs::exists(Ship::Context::GetPathRelativeToAppDirectory("default.sav"));
}

// save_file_reload() (the game-over path) restores each save from its in-memory
// backup slot [1], but this loader only fills slot [0], leaving the backups
// zeroed. A game over then copies zeros over the live save, which shows as a
// wiped file until restart and becomes permanent once anything saves. Mirror
// the loaded data into the backup slots so reload restores what was loaded.
static void MirrorSavesToBackupSlots(void) {
    for (int32_t fileIndex = 0; fileIndex < NUM_SAVE_FILES; fileIndex++) {
        gSaveBuffer.files[fileIndex][1] = gSaveBuffer.files[fileIndex][0];
    }
    gSaveBuffer.menuData[1] = gSaveBuffer.menuData[0];
}

void SaveFileLoadAll(void) {
    SaveFileFinishAchievementWrites();
    auto oldSave = Ship::Context::GetPathRelativeToAppDirectory("default.sav");
    if (ShouldLoadOldSaveFile()) {
        for (int32_t fileIndex = 0; fileIndex < NUM_SAVE_FILES; fileIndex++) {
            SaveFileDoSave(fileIndex);
        }
        // Move old save files to backup
        fs::rename(oldSave, Ship::Context::GetPathRelativeToAppDirectory("default.sav.bak"));
        MirrorSavesToBackupSlots();
        return;
    }

    // Read save files
    for (int32_t fileIndex = 0; fileIndex < NUM_SAVE_FILES; fileIndex++) {
        fs::path filepath = SavesPath() / ("save_" + std::to_string(fileIndex) + ".json");
        if (!fs::exists(filepath)) {
            continue;
        }

        std::ifstream file(filepath, std::ios::in);
        if (!file.is_open()) {
            continue;
        }

        json j;
        file >> j;
        // Migrate Existing Saves to Include Vanilla ShipSaveData.
        if (!j.contains("shipSaveData")) {
            j["shipSaveData"] = json::object();
            j["shipSaveData"]["features"] = ShipSaveFeatures{ .achievements = false, .rando = false };
        }

        gSaveBuffer.files[fileIndex][0] = j.get<struct SaveFile>();
        SaveModData::Load(fileIndex, j.value("mods", json::object()));
        file.close();
    }

    // Read global save file
    fs::path globalpath = SavesPath() / "global.json";
    if (fs::exists(globalpath)) {
        std::ifstream file(globalpath, std::ios::in);
        if (file.is_open()) {
            json j;
            file >> j;
            gSaveBuffer.menuData[0] = j.get<struct MainMenuSaveData>();
            file.close();
        }
    }

    MirrorSavesToBackupSlots();
}

void SaveMainMenuData(void) {
    std::ofstream file(SavesPath() / "global.json", std::ios::out);
    if (!file.is_open()) {
        return;
    }

    json j = gSaveBuffer.menuData[0];
    file << j.dump(1);
    file.close();
    if (file) {
        RestoreMainMenuData(0);
    }
}
}

static RegisterShipInitFunc initFunc(Init);