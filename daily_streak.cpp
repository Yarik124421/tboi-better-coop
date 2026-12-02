#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <cstring>
#include "call_patch.h"
#include "game_build.h"

using DailyStreakLog = void (*)(uint64_t, const char*, const char*, unsigned, int, int);

namespace {

constexpr size_t AppProgress = 20;
constexpr size_t ProgressEventCounters = 700;
constexpr size_t GameDailyId = 158416;
constexpr size_t GameDailyPractice = 158424;
constexpr size_t GameDailyEnding = 158684;
constexpr unsigned DailyInProgress = 191;
constexpr unsigned DailyWinsInARow = 192;
constexpr unsigned DailyWinsTotal = 193;
constexpr unsigned DailyBest = 521;
constexpr unsigned DailyLossesInARow = 522;
constexpr unsigned DailyDefeat = 1;

uintptr_t image;
DailyStreakLog logEvent;

template <typename T>
T Read(const void* base, size_t offset) {
    T value;
    std::memcpy(&value, static_cast<const uint8_t*>(base) + offset, sizeof(value));
    return value;
}

bool IncreasedByOne(uint32_t start, uint32_t end) {
    return end > start && end - start == 1;
}

void __cdecl ReconcileDailyStreak(uint32_t* personal, const uint32_t* sharedStart, uint32_t* sharedEnd) {
    const auto app = Read<const uint8_t*>(reinterpret_cast<const void*>(image), IsaacRelease::AppRva);
    const auto game = Read<const void*>(reinterpret_cast<const void*>(image), IsaacRelease::GameRva);
    if (!app || !game || personal != reinterpret_cast<const uint32_t*>(app + AppProgress + ProgressEventCounters) ||
        !Read<unsigned>(game, GameDailyId) || Read<uint8_t>(game, GameDailyPractice) ||
        sharedEnd[DailyInProgress] != 0) {
        return;
    }
    const auto manager = app + IsaacRelease::AppNetManager;
    if (Read<uintptr_t>(manager, 0) == Read<uintptr_t>(manager, sizeof(uintptr_t))) {
        return;
    }

    const auto ending = Read<unsigned>(game, GameDailyEnding);
    const bool won = ending > DailyDefeat && sharedEnd[DailyLossesInARow] == 0 &&
        IncreasedByOne(sharedStart[DailyWinsInARow], sharedEnd[DailyWinsInARow]) &&
        IncreasedByOne(sharedStart[DailyWinsTotal], sharedEnd[DailyWinsTotal]);
    const bool lost = ending == DailyDefeat && sharedEnd[DailyWinsInARow] == 0 &&
        IncreasedByOne(sharedStart[DailyLossesInARow], sharedEnd[DailyLossesInARow]);
    if (!won && !lost) {
        return;
    }

    personal[DailyInProgress] = 0;
    const unsigned opposite = won ? DailyLossesInARow : DailyWinsInARow;
    const unsigned advancing = won ? DailyWinsInARow : DailyLossesInARow;
    const uint32_t cleared = personal[opposite];
    personal[opposite] = 0;

    if (won) {
        // The original loop will apply the validated +1 to personal wins. Its
        // shared best-streak delta cannot represent the new personal record.
        const uint32_t next = personal[DailyWinsInARow] + 1;
        if (next > personal[DailyBest]) {
            personal[DailyBest] = next;
        }
        sharedEnd[DailyBest] = sharedStart[DailyBest];
    }
    if (logEvent) {
        logEvent(0, "daily_streak_merged", won ? "win" : "loss", Read<unsigned>(manager, IsaacRelease::NetFrame),
                 static_cast<int>(cleared), static_cast<int>(personal[advancing] + 1));
    }
}

__declspec(naked) void OnMergeEventCounters() {
    // At the overwritten instruction ECX is the first personal event counter.
    // EDI and EDX are the relative offsets of the start and end copies.
    __asm {
        pushfd
        pushad
        mov ebx, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        lea eax, [ecx+edx]
        lea esi, [ecx+edi]
        push eax
        push esi
        push ecx
        call ReconcileDailyStreak
        add esp, 12
        fxrstor [esp]
        mov esp, ebx
        popad
        popfd
        mov esi, 20Bh
        ret
    }
}

}

bool EnableDailyStreakFix(uintptr_t gameImage, DailyStreakLog logger) {
    image = gameImage;
    logEvent = logger;
    const CallPatch patches[] = {
        {0x52F11A, reinterpret_cast<uintptr_t>(OnMergeEventCounters), 5, {0xBE, 0x0B, 0x02, 0x00, 0x00}},
    };
    return InstallCallPatches(image, patches);
}
