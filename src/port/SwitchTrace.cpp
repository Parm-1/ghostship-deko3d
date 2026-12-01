#include "SwitchTrace.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <fcntl.h>
#include <inttypes.h>
#include <mutex>
#include <new>
#include <unistd.h>
#include <vector>

#include <imgui.h>
#include <switch.h>

namespace {

constexpr size_t EventCapacity = 524288;
constexpr size_t ClockCapacity = 1800;
constexpr uint32_t MaximumDelaySeconds = 3600;
constexpr uint32_t MaximumCaptureSeconds = 600;
constexpr char RequestFile[] = "switch-trace.on";
constexpr char OutputFile[] = "switch-trace.csv";

enum class Phase { None, Midpoint, Key };

struct TraceRow {
    const char* name;
    uint64_t ns;
    uint32_t frame;
    uint32_t tick;
    Phase phase;
    uint64_t args[3];
};

struct Dimensions {
    uint32_t width = 0;
    uint32_t height = 0;

    bool operator==(const Dimensions&) const = default;
};

std::vector<TraceRow> events;
std::vector<TraceRow> clockEvents;
size_t droppedEvents = 0;
size_t droppedClockEvents = 0;
uint64_t startTick = 0;
uint64_t requestTick = 0;
uint64_t startAfterTick = 0;
uint64_t stopAfterTick = 0;
uint32_t delaySeconds = 0;
uint32_t captureSeconds = 0;
uint64_t logicStart = 0;
uint32_t lastFrame = 0;
uint32_t frame = 0;
uint32_t tick = 0;
Phase phase = Phase::None;
bool enabled = false;
bool logicDispatched = false;
Dimensions output, internal, viewport;

Thread clockThread{};
std::mutex clockMutex;
std::condition_variable clockWake;
bool clockStarted = false;
bool clockStop = false;

const char* PhaseName(Phase value) {
    switch (value) {
        case Phase::None:
            return "none";
        case Phase::Midpoint:
            return "midpoint";
        case Phase::Key:
            return "key";
    }
    return "none";
}

// Clock service state is entirely owned by the sampler thread, including its
// service reference. The game thread reads its event buffer only after join.
void SampleClocks(void*) {
    constexpr std::array clkrstIds = { PcvModuleId_CpuBus, PcvModuleId_GPU, PcvModuleId_EMC };
    constexpr std::array pcvIds = { PcvModule_CpuBus, PcvModule_GPU, PcvModule_EMC };
    std::array<ClkrstSession, clkrstIds.size()> sessions{};
    std::array<bool, clkrstIds.size()> opened{};
    const bool modern = !hosversionBefore(8, 0, 0);
    const bool serviceAvailable = R_SUCCEEDED(modern ? clkrstInitialize() : pcvInitialize());
    if (modern && serviceAvailable) {
        for (size_t i = 0; i < sessions.size(); ++i) {
            opened[i] = R_SUCCEEDED(clkrstOpenSession(&sessions[i], clkrstIds[i], 3));
        }
    }

    std::unique_lock lock(clockMutex);
    while (!clockStop) {
        lock.unlock();
        uint32_t hz[3]{};
        if (serviceAvailable) {
            for (size_t i = 0; i < sessions.size(); ++i) {
                uint32_t value = 0;
                if (modern) {
                    if (opened[i] && R_SUCCEEDED(clkrstGetClockRate(&sessions[i], &value))) {
                        hz[i] = value;
                    }
                } else if (R_SUCCEEDED(pcvGetClockRate(pcvIds[i], &value))) {
                    hz[i] = value;
                }
            }
        }

        // A clock sample is independent of the game thread and describes the
        // reading at this instant, so do not copy its frame or tick identity.
        if (clockEvents.size() < ClockCapacity) {
            clockEvents.push_back({ "clocks", SwitchTraceNow(), 0, 0, Phase::None, { hz[0], hz[1], hz[2] } });
        } else {
            ++droppedClockEvents;
        }
        lock.lock();
        clockWake.wait_for(lock, std::chrono::seconds(1), [] { return clockStop; });
    }
    lock.unlock();

    if (serviceAvailable) {
        if (modern) {
            for (size_t i = 0; i < sessions.size(); ++i) {
                if (opened[i]) {
                    clkrstCloseSession(&sessions[i]);
                }
            }
            clkrstExit();
        } else {
            pcvExit();
        }
    }
}

void RecordDimensions(const char* name, Dimensions& previous, uint32_t width, uint32_t height) {
    if (enabled && previous != Dimensions{ width, height }) {
        previous = { width, height };
        SwitchTraceEvent(name, width, height, 0);
    }
}

bool WriteEvent(FILE* file, const TraceRow& event) {
    return std::fprintf(file, "%s,%" PRIu64 ",%" PRIu32 ",%" PRIu32 ",%s,%" PRIu64 ",%" PRIu64 ",%" PRIu64 "\n",
                        event.name, event.ns, event.frame, event.tick, PhaseName(event.phase), event.args[0],
                        event.args[1], event.args[2]) >= 0;
}

uint8_t MarkerChecksum(uint32_t id) {
    uint8_t crc = 0;
    for (int shift = 24; shift >= 0; shift -= 8) {
        crc ^= static_cast<uint8_t>(id >> shift);
        for (int bit = 0; bit < 8; ++bit) {
            crc = static_cast<uint8_t>((crc << 1) ^ ((crc & 0x80) ? 0x07 : 0));
        }
    }
    return crc;
}

} // namespace

int SwitchTraceEnabled() {
    return enabled;
}

uint64_t SwitchTraceNow() {
    return SwitchTraceNsFromTick(armGetSystemTick());
}

uint64_t SwitchTraceNsFromTick(uint64_t rawTick) {
    return armTicksToNs(rawTick - startTick);
}

void SwitchTraceEventAt(const char* name, uint64_t ns, uint64_t arg0, uint64_t arg1, uint64_t arg2) {
    if (!enabled) {
        return;
    }
    if (events.size() == EventCapacity) {
        ++droppedEvents;
        return;
    }
    events.push_back({ name, ns, frame, tick, phase, { arg0, arg1, arg2 } });
}

void SwitchTraceEvent(const char* name, uint64_t arg0, uint64_t arg1, uint64_t arg2) {
    if (enabled) {
        SwitchTraceEventAt(name, SwitchTraceNow(), arg0, arg1, arg2);
    }
}

void SwitchTraceStart() {
    FILE* request = std::fopen(RequestFile, "r");
    if (request == nullptr) {
        return;
    }

    std::array<char, 64> requestText{};
    const size_t length = std::fread(requestText.data(), 1, requestText.size(), request);
    const bool readFailed = std::ferror(request) != 0;
    std::fclose(request);
    const char* first = requestText.data();
    const char* last = first + length;
    while (first != last && std::isspace(static_cast<unsigned char>(*first))) {
        ++first;
    }
    while (first != last && std::isspace(static_cast<unsigned char>(last[-1]))) {
        --last;
    }
    bool valid = !readFailed && length < requestText.size();
    if (valid && first != last) {
        const auto delay = std::from_chars(first, last, delaySeconds);
        valid = delay.ec == std::errc{} && delaySeconds <= MaximumDelaySeconds;
        if (valid && delay.ptr != last) {
            first = delay.ptr;
            valid = std::isspace(static_cast<unsigned char>(*first));
            while (first != last && std::isspace(static_cast<unsigned char>(*first))) {
                ++first;
            }
            const auto duration = std::from_chars(first, last, captureSeconds);
            valid = valid && duration.ec == std::errc{} && duration.ptr == last &&
                    captureSeconds > 0 && captureSeconds <= MaximumCaptureSeconds;
        }
    }
    if (!valid) {
        std::fputs("Switch trace disabled: switch-trace.on expects empty content or a delay of 0 to 3600 seconds "
                   "followed by an optional capture duration of 1 to 600 seconds.\n", stderr);
        return;
    }

    if (access(OutputFile, F_OK) == 0) {
        std::fputs("Switch trace disabled: move the existing switch-trace.csv before capturing again.\n", stderr);
        return;
    }
    try {
        events.reserve(EventCapacity);
        clockEvents.reserve(ClockCapacity);
    } catch (const std::bad_alloc&) {
        std::fputs("Switch trace disabled: could not reserve capture memory.\n", stderr);
        return;
    }

    requestTick = armGetSystemTick();
    startAfterTick = requestTick + armNsToTicks(static_cast<uint64_t>(delaySeconds) * UINT64_C(1000000000));
    if (delaySeconds == 0) {
        SwitchTracePollStart();
    }
}

void SwitchTracePollStart() {
    if (enabled && stopAfterTick != 0 && armGetSystemTick() >= stopAfterTick) {
        SwitchTraceStop();
        return;
    }
    if (startAfterTick == 0) {
        return;
    }
    const uint64_t current = armGetSystemTick();
    if (current < startAfterTick) {
        return;
    }
    startAfterTick = 0;
    // Keep the captured marker IDs distinct from a previous run and leave
    // ample 32-bit space beyond the bounded event buffer.
    lastFrame = static_cast<uint32_t>(randomGet64() & UINT64_C(0x3fffffff));
    startTick = armGetSystemTick();
    if (captureSeconds != 0) {
        stopAfterTick = startTick + armNsToTicks(static_cast<uint64_t>(captureSeconds) * UINT64_C(1000000000));
    }
    enabled = true;
    SwitchTraceEvent("trace_start", 1, EventCapacity, armGetSystemTickFreq());
    if (delaySeconds != 0) {
        SwitchTraceEvent("warmup", delaySeconds, armTicksToNs(startTick - requestTick), 0);
        SwitchTraceStartClockSampling();
    }
}

void SwitchTraceStartClockSampling() {
    if (!enabled || clockStarted) {
        return;
    }
    constexpr size_t StackSize = 0x8000;
    const Result created = threadCreate(&clockThread, SampleClocks, nullptr, nullptr, StackSize, 0x3B, -2);
    if (R_FAILED(created)) {
        SwitchTraceEvent("clock_sampler_error", created, 0, 0);
        return;
    }
    const Result started = threadStart(&clockThread);
    if (R_FAILED(started)) {
        SwitchTraceEvent("clock_sampler_error", started, 0, 0);
        threadClose(&clockThread);
        return;
    }
    clockStarted = true;
}

void SwitchTraceStop() {
    if (!enabled) {
        return;
    }
    enabled = false;
    if (clockStarted) {
        {
            std::lock_guard lock(clockMutex);
            clockStop = true;
        }
        clockWake.notify_one();
        threadWaitForExit(&clockThread);
        threadClose(&clockThread);
    }
    // Deferred I/O keeps SD writes out of every timed frame. Preserve an existing
    // trace even if it arrived after this process started.
    const int fd = open(OutputFile, O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0) {
        std::perror("Switch trace could not create switch-trace.csv");
        return;
    }
    FILE* file = fdopen(fd, "w");
    if (file == nullptr) {
        std::perror("Switch trace could not open switch-trace.csv");
        close(fd);
        return;
    }

    std::stable_sort(events.begin(), events.end(), [](const TraceRow& a, const TraceRow& b) { return a.ns < b.ns; });
    bool ok = std::fputs("event,ns,frame,tick,phase,arg0,arg1,arg2\n", file) >= 0;
    auto clock = clockEvents.begin();
    for (const TraceRow& event : events) {
        while (ok && clock != clockEvents.end() && clock->ns < event.ns) {
            ok = WriteEvent(file, *clock++);
        }
        if (ok) {
            ok = WriteEvent(file, event);
        }
    }
    while (ok && clock != clockEvents.end()) {
        ok = WriteEvent(file, *clock++);
    }
    if (ok) {
        ok = WriteEvent(file, { "trace_stop", SwitchTraceNow(), 0, tick, Phase::None,
                                 { droppedEvents + droppedClockEvents, 0, 0 } });
    }
    const int closed = std::fclose(file);
    if (!ok || closed != 0) {
        std::fputs("Switch trace write failed. Treat switch-trace.csv as incomplete.\n", stderr);
    }
}

void SwitchTraceLogicBegin() {
    if (enabled) {
        logicStart = SwitchTraceNow();
        logicDispatched = false;
    }
}

void SwitchTraceLogicTick() {
    if (enabled) {
        ++tick;
        logicDispatched = true;
        SwitchTraceEventAt("logic_begin", logicStart, 0, 0, 0);
    }
}

void SwitchTraceLogicEnd() {
    if (enabled && logicDispatched) {
        SwitchTraceEvent("logic_end", 0, 0, 0);
        logicDispatched = false;
    }
}

void SwitchTraceSetKeyFrame(int keyFrame) {
    if (enabled) {
        phase = tick == 0 ? Phase::None : keyFrame ? Phase::Key : Phase::Midpoint;
    }
}

void SwitchTraceFrameBegin() {
    if (enabled) {
        frame = ++lastFrame;
        SwitchTraceEvent("frame_begin", 0, 0, 0);
    }
}

void SwitchTraceFrameEnd() {
    if (enabled) {
        if (frame != 0) {
            SwitchTraceEvent("frame_end", 0, 0, 0);
        }
        frame = 0;
        phase = Phase::None;
    }
}

void SwitchTraceMarker() {
    if (!enabled || frame == 0) {
        return;
    }
    ImGuiViewport* view = ImGui::GetMainViewport();
    const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
    if (scale.x <= 0 || scale.y <= 0 || view->Size.x * scale.x < 400 || view->Size.y * scale.y < 24) {
        SwitchTraceEvent("marker_missing", 0, 0, 0);
        return;
    }

    const auto pos = [&](float x, float y) {
        return ImVec2(view->Pos.x + x / scale.x, view->Pos.y + y / scale.y);
    };
    ImDrawList* draw = ImGui::GetForegroundDrawList(view);
    draw->AddRectFilled(pos(0, 0), pos(400, 24), IM_COL32_BLACK);
    const uint64_t bits = (UINT64_C(0xD3) << 40) | (static_cast<uint64_t>(frame) << 8) | MarkerChecksum(frame);
    for (int i = 0; i < 48; ++i) {
        if ((bits >> (47 - i)) & 1) {
            const float x = 8.0f + i * 8.0f;
            draw->AddRectFilled(pos(x, 8), pos(x + 8, 16), IM_COL32_WHITE);
        }
    }
}

void SwitchTraceOutput(uint32_t width, uint32_t height) {
    RecordDimensions("output", output, width, height);
}

void SwitchTraceInternal(uint32_t width, uint32_t height) {
    RecordDimensions("internal", internal, width, height);
}

void SwitchTraceViewport(uint32_t width, uint32_t height) {
    RecordDimensions("viewport", viewport, width, height);
}
