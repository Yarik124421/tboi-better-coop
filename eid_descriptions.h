#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace BetterCoop {

enum class EidKind { Collectible, Trinket, Pill, Card, HorsePill, Count };

// Stats in the order of the game's computed tooltip lines.
enum EidStat : uint8_t {
    EidSpeed = 1 << 0,
    EidTears = 1 << 1,
    EidDamage = 1 << 2,
    EidRange = 1 << 3,
    EidShotSpeed = 1 << 4,
    EidLuck = 1 << 5,
};

struct EidBullet {
    std::string text;
    // Stats changed by an "↑/↓ {{Stat}} <number>" bullet; 0 for other text.
    uint8_t changedStats = 0;
};

class EidDescriptions {
public:
    using Lines = std::vector<EidBullet>;
    void Load(const std::filesystem::path& gameDirectory, std::string_view locale);
    const Lines* Find(EidKind kind, int id) const;
    size_t Count(EidKind kind) const;

private:
    void ReadFile(const std::filesystem::path& path, bool russian);
    std::array<std::map<int, Lines>, static_cast<size_t>(EidKind::Count)> entries_;
};

}  // namespace BetterCoop
