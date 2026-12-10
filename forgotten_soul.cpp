#define WIN32_LEAN_AND_MEAN
#include "call_patch.h"

namespace {

// TeleportWithFamiliars has EDI = player and ESI = familiar. The next JNZ
// consumes the comparison flags. Variant 900 must use the player's own body:
// bodies spawned without a spawner share the fallback owner (player zero).
void __declspec(naked) CompareTeleportOwner() {
    __asm {
        cmp dword ptr [esi + 2Ch], 384h
        je boneBody
        cmp dword ptr [esi + 410h], edi
        ret
    boneBody:
        cmp dword ptr [edi + 1D9Ch], esi
        ret
    }
}

}

bool EnableForgottenSoulFix(uintptr_t image) {
    const CallPatch patches[] = {
        {0x3D6833, reinterpret_cast<uintptr_t>(CompareTeleportOwner), 6,
         {0x39, 0xBE, 0x10, 0x04, 0x00, 0x00}},
    };
    return InstallCallPatches(image, patches);
}
