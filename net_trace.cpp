#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <process.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include "call_patch.h"
#include "net_diagnostics.h"
#include "game_build.h"

namespace {

HANDLE wireOnline;

using namespace IsaacRelease;
constexpr uintptr_t CreateMessageRva = 0x643840;
constexpr uintptr_t SendMessageRva = 0x699A60;
constexpr uintptr_t DequeueMessageRva = 0x699E60;
constexpr uintptr_t ProcessInputRva = 0x5103B0;
constexpr uintptr_t CheckInputRva = 0x510090;
constexpr uintptr_t AdvanceFrameRva = 0x523860;
constexpr size_t RunGenerationOffset = AppNetManager + 24;
constexpr int Unknown = -1;
constexpr uint64_t FreezeUs = 100'000;

using CreateMessage = int (__stdcall *)(void*, int, const void*, int, char);
using NativeSend = bool (__thiscall *)(void*, const void*, char, void*, int);
using DequeueMessage = void* (__thiscall *)(void*, void*, char, char);
using ProcessInput = char (__thiscall *)(void*, const void*, int);
using CheckInput = char (__thiscall *)(void*, int, int);
using AdvanceFrame = char (__thiscall *)(void*);

uintptr_t image;
std::atomic<bool> recording;
std::atomic<unsigned> lost;
LONGLONG startCounter;
LONGLONG counterFrequency;
uint64_t startedUtcUs;
HANDLE startWriter;
HANDLE traceFile;
wchar_t traceDirectory[MAX_PATH];

template<class T>
T Read(const void* object, size_t offset = 0) {
    T value;
    std::memcpy(&value, static_cast<const uint8_t*>(object) + offset, sizeof(value));
    return value;
}

template<class T>
T At(uintptr_t rva) {
    return reinterpret_cast<T>(image + rva);
}

uint64_t NowUs() {
    LARGE_INTEGER counter;
    QueryPerformanceCounter(&counter);
    const auto delta = counter.QuadPart - startCounter;
    return (delta / counterFrequency) * 1'000'000 + (delta % counterFrequency) * 1'000'000 / counterFrequency;
}

struct Packet {
    uint64_t generation = 0;
    int frame = Unknown;
    int bytes = Unknown;
};

Packet ReadPayload(const void* payload, int bytes) {
    Packet packet;
    packet.bytes = bytes;
    if (payload && (bytes == 32 || bytes == 48)) {
        // The first 16 bytes are checksum metadata. The input record starts with its frame.
        if (bytes == 48 && Read<uint32_t>(payload, 32) != 0x314E5552) {
            return packet;
        }
        packet.frame = Read<int>(payload, 16);
        if (bytes == 48) {
            packet.generation = Read<uint64_t>(payload, 36);
        }
    }
    return packet;
}

Packet ReadMessage(const void* message) {
    if (!message || Read<unsigned>(message, 12) != 1) {
        return {};
    }
    const auto head = Read<const void*>(message, 8);
    const auto fragment = head ? Read<const void*>(head) : nullptr;
    if (!fragment || fragment == head) {
        return {};
    }
    const auto bytes = Read<int>(fragment, 24);
    const auto data = Read<const uint8_t*>(fragment, 20);
    if (!data || bytes < 8 || data[5] != 1) {
        return {};
    }
    return ReadPayload(data + 8, bytes - 8);
}

struct Context {
    uint64_t generation = 0;
    int frame = Unknown;
    int world = Unknown;
    int room = Unknown;
    int roomTransition = Unknown;
    int stageTransition = Unknown;
    int inputDelay = Unknown;
    int desync = Unknown;
    int pendingJoins = Unknown;
};

Context ReadContext() {
    const auto app = *At<const uint8_t**>(AppRva);
    if (!app || Read<unsigned>(app, 8) != 2 || !Read<uint8_t>(app, AppOnlineRun)) {
        return {};
    }
    const auto manager = app + AppNetManager;
    Context context;
    context.generation = Read<uint64_t>(app, RunGenerationOffset);
    context.frame = Read<int>(manager, NetFrame);
    context.desync = Read<int>(manager, NetDesyncState);
    context.pendingJoins = Read<int>(manager, NetPendingCount);
    context.inputDelay = Read<uint8_t>(manager, 76) && !context.desync
        ? Read<int>(manager, 68) : 0;
    const auto game = *At<const void**>(GameRva);
    if (game) {
        context.world = Read<int>(game, 0x26508);
        context.room = Read<int>(game, GameRoomIndex);
        context.roomTransition = Read<int>(game, GameRoomTransition);
        context.stageTransition = Read<int>(game, GameStageTransition);
    }
    return context;
}

struct Device {
    int id = Unknown;
    const char* role = "";
    int buffered = Unknown;
    int latest = Unknown;
    int hasFrame = Unknown;
};

Device Identify(const void* device) {
    const auto profile = Read<const void*>(device, DeviceProfile);
    return {Read<int>(device, 12), profile ? (Read<uint8_t>(profile) & 1 ? "local" : "remote") : "unknown"};
}

Device InspectBuffer(const void* device, int frame) {
    auto info = Identify(device);
    constexpr size_t buffer = 928;
    const auto head = Read<const void*>(device, buffer);
    info.buffered = Read<int>(device, buffer + 4);
    info.hasFrame = 0;
    if (!head || info.buffered <= 0) {
        return info;
    }
    const auto latest = Read<const void*>(head, 8);
    if (latest && latest != head) {
        info.latest = Read<int>(latest, 16);
    }
    auto node = Read<const void*>(head, 4);
    for (unsigned n = 0; node && node != head && !Read<uint8_t>(node, 13) && n < 48; ++n) {
        const auto key = Read<int>(node, 16);
        if (key == frame) {
            info.hasFrame = 1;
            break;
        }
        node = Read<const void*>(node, frame < key ? 0 : 8);
    }
    return info;
}

struct Row {
    uint64_t time;
    const char* event;
    Context context{};
    Packet packet{};
    Device device{};
    int result = Unknown;
    uint64_t duration = 0;
};

constexpr size_t QueueSize = 8192;
Row queue[QueueSize];
SRWLOCK queueLock = SRWLOCK_INIT;
size_t first, pending;

void Record(const Row& row) {
    if (!recording.load(std::memory_order_relaxed)) {
        return;
    }
    // Diagnostics never block the simulation or send path on the writer.
    if (TryAcquireSRWLockExclusive(&queueLock)) {
        if (pending < QueueSize) {
            queue[(first + pending++) % QueueSize] = row;
            ReleaseSRWLockExclusive(&queueLock);
            return;
        }
        ReleaseSRWLockExclusive(&queueLock);
    }
    lost.fetch_add(1, std::memory_order_relaxed);
}

constexpr char Header[] = "utc_us\telapsed_us\tevent\trun_generation\tpacket_generation\tnet_frame\tinput_frame"
    "\tdevice\trole\tpayload_bytes\tresult\tduration_us\tbuffered\tlatest_frame\thas_frame\tinput_delay"
    "\tworld_frame\troom\troom_transition\tstage_transition\tdesync_state\tpending_joins\n";
constexpr DWORD PartLimit = 64 * 1024 * 1024;

bool WriteBatch(const char* bytes, DWORD size) {
    DWORD written = 0;
    return WriteFile(traceFile, bytes, size, &written, nullptr) && written == size;
}

bool OpenPart(unsigned part) {
    wchar_t path[MAX_PATH];
    if (swprintf_s(path, L"%ls\\inputs-%u.tsv", traceDirectory, part) < 0) {
        return false;
    }
    traceFile = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (traceFile == INVALID_HANDLE_VALUE) {
        return false;
    }
    if (!WriteBatch(Header, sizeof(Header) - 1)) {
        CloseHandle(traceFile);
        traceFile = INVALID_HANDLE_VALUE;
        return false;
    }
    return true;
}

unsigned __stdcall WriteTrace(void*) {
    WaitForSingleObject(startWriter, INFINITE);
    CloseHandle(startWriter);
    unsigned part = 0;
    DWORD partBytes = sizeof(Header) - 1;
    while (recording.load(std::memory_order_acquire)) {
        Row rows[128];
        AcquireSRWLockExclusive(&queueLock);
        size_t count = pending < _countof(rows) ? pending : _countof(rows);
        const size_t contiguous = QueueSize - first;
        if (count > contiguous) {
            count = contiguous;
        }
        std::memcpy(rows, queue + first, count * sizeof(Row));
        first = (first + count) % QueueSize;
        pending -= count;
        ReleaseSRWLockExclusive(&queueLock);
        if (const unsigned dropped = lost.exchange(0, std::memory_order_relaxed)) {
            Record({NowUs(), "trace_rows_lost", {}, {}, {}, static_cast<int>(dropped)});
        }
        if (!count) {
            Sleep(100);
            continue;
        }
        char batch[128 * 384];
        size_t size = 0;
        for (size_t i = 0; i < count; ++i) {
            const auto& row = rows[i];
            const auto& c = row.context;
            const auto& p = row.packet;
            const auto& d = row.device;
            const int line = sprintf_s(batch + size, sizeof(batch) - size,
                "%llu\t%llu\t%s\t%llu\t%llu\t%d\t%d\t%d\t%s\t%d\t%d\t%llu\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\n",
                startedUtcUs + row.time, row.time, row.event, c.generation, p.generation, c.frame, p.frame,
                d.id, d.role, p.bytes, row.result, row.duration, d.buffered, d.latest, d.hasFrame, c.inputDelay,
                c.world, c.room, c.roomTransition, c.stageTransition, c.desync, c.pendingJoins);
            if (line > 0) {
                size += line;
            }
        }
        if (partBytes + size > PartLimit) {
            CloseHandle(traceFile);
            traceFile = INVALID_HANDLE_VALUE;
            part ^= 1;
            if (!OpenPart(part)) {
                break;
            }
            partBytes = sizeof(Header) - 1;
        }
        if (!WriteBatch(batch, static_cast<DWORD>(size))) {
            break;
        }
        partBytes += static_cast<DWORD>(size);
    }
    recording.store(false, std::memory_order_relaxed);
    if (traceFile != INVALID_HANDLE_VALUE) {
        CloseHandle(traceFile);
    }
    return 0;
}

int __stdcall OnCreate(void* result, int type, const void* data, int size, char reliable) {
    if (type == 1 && recording.load(std::memory_order_relaxed)) {
        const auto context = ReadContext();
        if (context.frame != Unknown) {
            Record({NowUs(), "input_serialized", context, ReadPayload(data, size)});
        }
    }
    return At<CreateMessage>(CreateMessageRva)(result, type, data, size, reliable);
}

bool __fastcall OnSend(void* backend, void*, const void* peer, char reliable, void* message, int reference) {
    const auto packet = recording.load(std::memory_order_relaxed) ? ReadMessage(message) : Packet{};
    const auto start = packet.bytes != Unknown ? NowUs() : 0;
    const auto result = At<NativeSend>(SendMessageRva)(backend, peer, reliable, message, reference);
    if (packet.bytes != Unknown) {
        const auto end = NowUs();
        // Native result describes the backend call. It is independent of remote delivery.
        Record({end, "backend_send", {}, packet, {}, result, end - start});
    }
    return result;
}

void* __fastcall OnDequeue(void* queueOwner, void*, void* result, char type, char remove) {
    void* returned = At<DequeueMessage>(DequeueMessageRva)(queueOwner, result, type, remove);
    if (recording.load(std::memory_order_relaxed)) {
        const auto context = ReadContext();
        const auto packet = ReadMessage(Read<const void*>(result));
        if (packet.bytes != Unknown) {
            Record({NowUs(), "input_dequeued", context, packet});
        }
    }
    return returned;
}

char __fastcall OnProcess(void* device, void*, const void* message, int reference) {
    const bool enabled = recording.load(std::memory_order_relaxed);
    const auto packet = enabled ? ReadMessage(message) : Packet{};
    const auto context = enabled ? ReadContext() : Context{};
    const auto info = enabled ? Identify(device) : Device{};
    const auto result = At<ProcessInput>(ProcessInputRva)(device, message, reference);
    if (enabled) {
        Record({NowUs(), "input_processed", context, packet, info, result});
    }
    return result;
}

// AdvanceFrame calls CheckInput synchronously for each device on the simulation thread.
struct DeviceChecks {
    const void* blocked[4]{};
    unsigned count = 0;
};
thread_local DeviceChecks* checks;

char __fastcall OnCheck(void* device, void*, int profile, int reference) {
    const auto result = At<CheckInput>(CheckInputRva)(device, profile, reference);
    if (!result && checks && checks->count < _countof(checks->blocked)) {
        checks->blocked[checks->count++] = device;
    }
    return result;
}

struct Wait {
    Context context;
    uint64_t started;
    uint64_t nextSample;
    bool reported;
};

char __fastcall OnAdvance(void* manager, void*) {
    static Context previous;
    static uint64_t lastUpdate, nextTick;
    static Wait wait{};
    const auto before = recording.load(std::memory_order_relaxed) ? ReadContext() : Context{};
    if (before.frame == Unknown) {
        lastUpdate = 0;
        nextTick = 0;
        wait = {};
        return At<AdvanceFrame>(AdvanceFrameRva)(manager);
    }
    static bool wireSignaled;
    if (wireOnline && !wireSignaled) {
        wireSignaled = SetEvent(wireOnline) != FALSE;
    }
    const auto now = NowUs();
    if (lastUpdate && before.generation == previous.generation && before.frame >= previous.frame &&
        now - lastUpdate >= FreezeUs) {
        Record({now, "update_gap", before, {}, {}, Unknown, now - lastUpdate});
    }
    lastUpdate = now;
    previous = before;
    if (now >= nextTick) {
        Record({now, "tick", before});
        nextTick = now + 1'000'000;
    }

    DeviceChecks sample;
    auto* prior = checks;
    checks = &sample;
    const auto result = At<AdvanceFrame>(AdvanceFrameRva)(manager);
    checks = prior;
    const auto after = ReadContext();
    const auto end = NowUs();
    const bool stalled = after.generation == before.generation && after.frame == before.frame;
    if (wait.started && (!stalled || wait.context.frame != before.frame || wait.context.generation != before.generation)) {
        if (wait.reported) {
            Record({end, "wait_end", wait.context, {}, {}, result, end - wait.started});
        }
        wait = {};
    }
    if (stalled) {
        if (!wait.started) {
            wait = {before, now, now + FreezeUs, false};
        }
        if (end >= wait.nextSample) {
            if (!sample.count) {
                Record({end, "wait_without_blocked_device", after, {}, {}, result, end - wait.started});
            }
            for (unsigned i = 0; i < sample.count; ++i) {
                Record({end, "wait_input", after, {}, InspectBuffer(sample.blocked[i], before.frame),
                        0, end - wait.started});
            }
            wait.reported = true;
            wait.nextSample = end + 250'000;
        }
    }
    return result;
}

bool MakeTraceDirectory() {
    wchar_t root[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, root, _countof(root));
    if (!length || length >= _countof(root)) {
        return false;
    }
    auto* name = std::wcsrchr(root, L'\\');
    if (!name) {
        return false;
    }
    *name = L'\0';
    wchar_t path[MAX_PATH];
    for (auto suffix : {L"tools", L"tools\\IsaacNetDiag", L"tools\\IsaacNetDiag\\net-trace"}) {
        if (swprintf_s(path, L"%ls\\%ls", root, suffix) < 0 ||
            (!CreateDirectoryW(path, nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)) {
            return false;
        }
    }
    SYSTEMTIME utc;
    GetSystemTime(&utc);
    return swprintf_s(traceDirectory, L"%ls\\%04u%02u%02u-%02u%02u%02u-%03u-%lu", path,
                      utc.wYear, utc.wMonth, utc.wDay, utc.wHour, utc.wMinute, utc.wSecond,
                      utc.wMilliseconds, GetCurrentProcessId()) >= 0 &&
        CreateDirectoryW(traceDirectory, nullptr);
}

}

const char* EnableNetTrace(uintptr_t gameImage, const wchar_t* gameFile, bool wireTrace,
                           const std::wstring& udpProbe) {
    image = gameImage;
    LARGE_INTEGER frequency, counter;
    FILETIME time;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&counter);
    GetSystemTimePreciseAsFileTime(&time);
    startCounter = counter.QuadPart;
    counterFrequency = frequency.QuadPart;
    startedUtcUs = ((uint64_t{time.dwHighDateTime} << 32) | time.dwLowDateTime) / 10 - 11'644'473'600'000'000ULL;

    const CallPatch patches[] = {
        RedirectCall(0x5112FB, CreateMessageRva, reinterpret_cast<uintptr_t>(OnCreate)),
        RedirectCall(0x643B1A, SendMessageRva, reinterpret_cast<uintptr_t>(OnSend)),
        RedirectCall(0x52270A, DequeueMessageRva, reinterpret_cast<uintptr_t>(OnDequeue)),
        RedirectCall(0x5227F7, ProcessInputRva, reinterpret_cast<uintptr_t>(OnProcess)),
        RedirectCall(0x5238DC, CheckInputRva, reinterpret_cast<uintptr_t>(OnCheck)),
        RedirectCall(0x51BE9D, AdvanceFrameRva, reinterpret_cast<uintptr_t>(OnAdvance)),
    };
    if (!MakeTraceDirectory() || !OpenPart(0)) {
        return "cannot_open_trace";
    }
    startWriter = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    const auto thread = startWriter ? _beginthreadex(nullptr, 0, WriteTrace, nullptr, 0, nullptr) : 0;
    if (!thread) {
        if (startWriter) {
            CloseHandle(startWriter);
        }
        CloseHandle(traceFile);
        return "cannot_start_writer";
    }
    const auto worker = reinterpret_cast<HANDLE>(thread);
    SetThreadPriority(worker, THREAD_PRIORITY_BELOW_NORMAL);
    CloseHandle(worker);
    // Optional diagnostics share the same session folder and UTC timeline.
    if (wireTrace) {
        wireOnline = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    }
    const bool installed = InstallCallPatches(image, patches);
    recording.store(installed, std::memory_order_release);
    SetEvent(startWriter);
    if (!installed) {
        if (wireOnline) {
            CloseHandle(wireOnline);
            wireOnline = nullptr;
        }
        return "unexpected_call_bytes";
    }
    Record({NowUs(), "trace_started"});
    StartNetworkDiagnostics(gameFile, traceDirectory, wireTrace, wireOnline, udpProbe);
    return nullptr;
}
