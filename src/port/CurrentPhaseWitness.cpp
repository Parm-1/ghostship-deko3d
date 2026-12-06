#if defined(__SWITCH__) && defined(GHOSTSHIP_SWITCH_DEKO3D) && !defined(GHOSTSHIP_SWITCH_TRACE)
#include "fast/current_phase_witness.h"

#include <array>
#include <cstdio>
#include <switch.h>

bool gPhaseWitnessEnabled = false;
uint32_t gPhaseWitnessPush = 0;
uint16_t gPhaseWitnessSlot = PhaseNoSlot;

namespace {
struct Header {
    char magic[8];
    uint32_t version;
    uint32_t recordBytes;
    uint64_t frequency;
};

struct Record {
    uint64_t timestamp;
    uint64_t value;
    uint32_t push;
    uint32_t schedule;
    uint16_t event;
    uint16_t slot;
    uint32_t detail;
    uint64_t reserved;
};

static_assert(sizeof(Header) == 24);
static_assert(sizeof(Record) == 40);

std::array<Record, 4096> records;
size_t used = 0;
std::FILE* output = nullptr;
uint32_t nextSchedule = 0;
uint32_t schedule = 0;
constexpr uint32_t kLastPush = 8192;

bool WriteRecords() {
    const size_t count = used;
    used = 0;
    return std::fwrite(records.data(), sizeof(Record), count, output) == count && std::fflush(output) == 0;
}
} // namespace

void PhaseWitnessStart() {
    auto* marker = std::fopen("./render96-current-phase.on", "rb");
    if (!marker) {
        return;
    }
    std::fclose(marker);
    output = std::fopen("./render96-current-phase.bin", "wb");
    if (!output) {
        return;
    }
    const Header header{{'G', 'S', 'P', 'H', 'A', 'S', 'E', '\0'}, 1, sizeof(Record), armGetSystemTickFreq()};
    if (std::fwrite(&header, sizeof(Header), 1, output) != 1 || std::fflush(output) != 0) {
        std::fclose(output);
        output = nullptr;
        return;
    }
    gPhaseWitnessEnabled = true;
    Fast::ShaderCacheWitnessStart();
}

void PhaseWitnessStop() {
    Fast::ShaderCacheWitnessStop();
    if (output) {
        WriteRecords();
        std::fclose(output);
        output = nullptr;
    }
    gPhaseWitnessEnabled = false;
}

uint64_t PhaseWitnessNow() {
    return armGetSystemTick();
}

uint64_t PhaseWitnessFrequency() {
    return armGetSystemTickFreq();
}

void PhaseWitnessRecord(PhaseEvent event, uint32_t detail, uint64_t value) {
    if (used == records.size()) {
        // Only flush at push boundaries. Disable incomplete runs visibly in the
        // raw records if a single buffer cannot hold the unexpected workload.
        records.back() = {PhaseWitnessNow(), 0, gPhaseWitnessPush, schedule, 0, gPhaseWitnessSlot, 1, 0};
        PhaseWitnessStop();
        return;
    }
    records[used++] = {PhaseWitnessNow(), value, gPhaseWitnessPush, schedule, static_cast<uint16_t>(event),
                       gPhaseWitnessSlot, detail, 0};
}

void PhaseWitnessBeginPush() {
    ++gPhaseWitnessPush;
    PhaseWitnessRecord(PhasePushBegin, 0, 0);
}

void PhaseWitnessFinishPush() {
    PhaseWitnessRecord(PhasePushEnd, 0, 0);
    if (!gPhaseWitnessEnabled) {
        return;
    }
    if (gPhaseWitnessPush == kLastPush) {
        PhaseWitnessStop();
    } else if (gPhaseWitnessPush % 64 == 0) {
        const uint64_t before = PhaseWitnessNow();
        if (WriteRecords()) {
            PhaseWitnessRecord(PhaseWriteCost, 0, PhaseWitnessNow() - before);
            Fast::ShaderCacheWitnessFlush();
        } else {
            PhaseWitnessStop();
        }
    }
}

void PhaseWitnessBeginSchedule() {
    schedule = ++nextSchedule;
    PhaseWitnessRecord(PhaseProcessBegin, 0, 0);
}

void PhaseWitnessFinishSchedule() {
    PhaseWitnessRecord(PhaseProcessEnd, 0, 0);
    schedule = 0;
}
#endif
