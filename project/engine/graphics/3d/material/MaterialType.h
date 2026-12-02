#pragma once

#include <cstdint>

namespace engine {

// シーン・リプレイ・GPUで共有する固定の材質番号。既存データと対応するよう各値を明示する。
enum class MaterialType : std::int32_t {
    kStandard = 0,
    kGlass = 1,
    kCrystal = 2,
    kHologram = 3,
    kDissolve = 4,
    kLegacyMagma = 5,
    kCelShaded = 6,
    kLocalFog = 7,
    kWater = 8,
    kMagma = 9,
    kThickIce = 10,
    kFire = 11,
    kLaser = 12,
    kSlimeGel = 13,
    kShockwave = 14,
    kLiquidContact = 15,
    kDamageCrack = 16,
    kUpdraft = 17,
    kStunBind = 18,
    kCrownUnlock = 19,
    kPoisonSpore = 20,
    kCloud = 21,
    kGatePortal = 22,
    kStylizedTerrain = 23,
    kDashPanel = 24,
    kSlimeSoft = 25,
    kWindOrb = 26,
    kPrismCrystal = 27,
    kDecal = 28,
    kMeadowTurf = 29,
    kAnimatedGrass = 30,
    kAnimatedFoliage = 31,
    kMeadowPath = 32,
    kIslandSoil = 33,
    kGardenProp = 34,
    kBasalt = 35,
    kSolidTerrain = 36,
};

// JSON・GPU・ImGuiへ渡す固定番号を返す。
constexpr std::int32_t ToMaterialId(MaterialType type) noexcept {
    return static_cast<std::int32_t>(type);
}

} // namespace engine
