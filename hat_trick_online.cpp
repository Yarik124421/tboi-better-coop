#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <cstring>
#include "call_patch.h"
#include "game_build.h"

namespace {

constexpr uintptr_t NotifyGameEndRva = 0x51DB10;
constexpr uintptr_t IsRunProgressBlockedRva = 0x30C0B0;
constexpr uintptr_t AddEventCounterRva = 0x53EFD0;
constexpr uintptr_t IsLocalUserInStartRosterRva = 0x5306A0;
constexpr uintptr_t UnlockAchievementRva = 0x53EEB0;
constexpr uintptr_t NotifySteamAchievementRva = 0x53EC20;
constexpr size_t AppProgress = 20;
constexpr size_t StartingRoster = 0x1098;
constexpr size_t AnnounceAchievements = 2;
constexpr size_t AchievementFlags = 56;
constexpr size_t EventCounters = 700;
constexpr int OnlineStreakEvent = 497;
constexpr int HatTrick = 322;
constexpr int AchievementCount = 642;

using NotifyGameEnd = int (__thiscall *)(void*, int, char);
using IsRunProgressBlocked = bool (__thiscall *)(const void*);
using AddEventCounter = char (__thiscall *)(uint8_t*, int, int);
using IsLocalUserInStartRoster = char (__thiscall *)(const uint64_t*);
using UnlockAchievement = char (__thiscall *)(uint8_t*, int);
using NotifySteamAchievement = void (__thiscall *)(uint8_t*, int);

uintptr_t image;
thread_local uint8_t* eligibleProgress;

template <class T>
T At(uintptr_t rva) {
    return reinterpret_cast<T>(image + rva);
}

bool IsStartingPlayer(const void* manager) {
    uint64_t roster[4];
    std::memcpy(roster, static_cast<const uint8_t*>(manager) + StartingRoster, sizeof(roster));
    uint64_t participant = 0;
    for (const auto id : roster) {
        if (id != 0) {
            participant = id;
            break;
        }
    }
    if (!participant) {
        return false;
    }
    // Exclude empty slots when the platform has no local user.
    for (auto& id : roster) {
        if (!id) {
            id = participant;
        }
    }
    return At<IsLocalUserInStartRoster>(IsLocalUserInStartRosterRva)(roster) != 0;
}

int __fastcall OnNotifyWin(void* manager, void*, int result, char countStreak) {
    auto* const app = *At<uint8_t**>(IsaacRelease::AppRva);
    const auto* const game = *At<const void**>(IsaacRelease::GameRva);
    struct RestoreEligibility {
        uint8_t* previous;
        ~RestoreEligibility() { eligibleProgress = previous; }
    } scope{eligibleProgress};
    eligibleProgress = app && game && manager == app + IsaacRelease::AppNetManager &&
        result == 1 && countStreak && IsStartingPlayer(manager) &&
        !At<IsRunProgressBlocked>(IsRunProgressBlockedRva)(game) ? app + AppProgress : nullptr;
    return At<NotifyGameEnd>(NotifyGameEndRva)(manager, result, countStreak);
}

void UnlockHatTrick(uint8_t* progress) {
    // NotifyGameEnd clears the starting roster before it updates the personal
    // streak. Keep the eligibility checked at entry, and leave the roster alone.
    const auto* manager = progress - AppProgress + IsaacRelease::AppNetManager;
    uintptr_t devices[2];
    std::memcpy(devices, manager, sizeof(devices));
    const bool forwardSteam = progress[AnnounceAchievements] && devices[0] != devices[1] &&
        !At<IsLocalUserInStartRoster>(IsLocalUserInStartRosterRva)(
            reinterpret_cast<const uint64_t*>(manager + StartingRoster));
    uint8_t previousFlags[AchievementCount];
    if (forwardSteam) {
        std::memcpy(previousFlags, progress + AchievementFlags, sizeof(previousFlags));
    }
    if (At<UnlockAchievement>(UnlockAchievementRva)(progress, HatTrick) && forwardSteam) {
        // The native unlock may also award a dependent achievement such as Dead God.
        const auto notify = At<NotifySteamAchievement>(NotifySteamAchievementRva);
        for (int id = 1; id < AchievementCount; ++id) {
            if (!previousFlags[id] && progress[AchievementFlags + id]) {
                notify(progress, id);
            }
        }
    }
}

char __fastcall OnAddOnlineStreak(uint8_t* progress, void*, int eventId, int delta) {
    const auto add = At<AddEventCounter>(AddEventCounterRva);
    if (!eligibleProgress || progress != eligibleProgress || eventId != OnlineStreakEvent || delta != 1) {
        return add(progress, eventId, delta);
    }

    const auto* streak = progress + EventCounters + sizeof(uint32_t) * OnlineStreakEvent;
    uint32_t before, after;
    std::memcpy(&before, streak, sizeof(before));
    const char result = add(progress, eventId, delta);
    std::memcpy(&after, streak, sizeof(after));
    if (after >= 3 && after == before + 1 && !progress[AchievementFlags + HatTrick]) {
        UnlockHatTrick(progress);
    }
    return result;
}

}

bool EnableHatTrickOnline(uintptr_t gameImage) {
    image = gameImage;
    const CallPatch patches[] = {
        RedirectCall(0x571192, NotifyGameEndRva, reinterpret_cast<uintptr_t>(OnNotifyWin)),
        RedirectCall(0x51DCED, AddEventCounterRva, reinterpret_cast<uintptr_t>(OnAddOnlineStreak)),
    };
    return InstallCallPatches(image, patches);
}
