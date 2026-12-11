#pragma once

#include "engine/graphics/3d/material/MaterialType.h"
#include <array>
#include <cstdint>
#include <string_view>

namespace engine {

// 保存済みの整数は互換用の固定値。新しい通常材質は文字列IDを使用する。
namespace materialRenderPolicy {
enum class Pass : std::uint8_t { kOpaque, kTransparent, kLocalFog, kSpecial };
enum class SpecialKind : std::uint8_t {
    kNone, kWater, kMagma, kIce, kFire, kLaser, kSlimeGel, kShockwave,
    kLiquidContact, kDamageCrack, kUpdraft, kStunBind, kCrownUnlock,
    kPoisonSpore, kCloud, kGatePortal, kWindOrb,
};
// 追加で必要な描画入力のビット集合。画面色・深度・エフェクト定数を個別に表す。
enum Input : std::uint8_t { NoExtraInput = 0, SceneColor = 1, SceneDepth = 2, EffectParameters = 4 };
// 保存済み材質番号とID・描画パス・必要入力の対応。
// 関連：BaseScene / MeshRenderer / Object3DCommon（描画分類）
struct LegacyMaterial {
    engine::MaterialType type;
    std::string_view id;
    const char* displayName;
    Pass pass;
    SpecialKind special;
    std::uint8_t inputs;
};
// ID と番号はシーンJSON・Replayとの互換性のため変更しない。
inline constexpr std::array<LegacyMaterial, 32> kLegacyMaterials = {{
    {engine::MaterialType::kStandard, "standard", "通常 (Standard)", Pass::kOpaque, SpecialKind::kNone, NoExtraInput},
    {engine::MaterialType::kGlass, "glass", "ガラス (Glass)", Pass::kTransparent, SpecialKind::kNone, NoExtraInput},
    {engine::MaterialType::kCrystal, "crystal", "氷・宝石 (Ice/Crystal)", Pass::kOpaque, SpecialKind::kNone, NoExtraInput},
    {engine::MaterialType::kHologram, "hologram", "ホログラム (Hologram)", Pass::kOpaque, SpecialKind::kNone, NoExtraInput},
    {engine::MaterialType::kDissolve, "dissolve", "消滅 (Dissolve)", Pass::kOpaque, SpecialKind::kNone, NoExtraInput},
    {engine::MaterialType::kLegacyMagma, "legacy_magma", "旧マグマ (Emissive)", Pass::kOpaque, SpecialKind::kNone, NoExtraInput},
    {engine::MaterialType::kCelShaded, "cel_shaded", "トゥーン調 (Cel Shaded)", Pass::kOpaque, SpecialKind::kNone, NoExtraInput},
    {engine::MaterialType::kLocalFog, "local_fog", "ローカルフォグ (Local Fog)", Pass::kLocalFog, SpecialKind::kNone, NoExtraInput},
    {engine::MaterialType::kWater, "water", "水 (Water)", Pass::kSpecial, SpecialKind::kWater, 7},
    {engine::MaterialType::kMagma, "magma", "新マグマ (Magma)", Pass::kSpecial, SpecialKind::kMagma, 7},
    {engine::MaterialType::kThickIce, "thick_ice", "分厚い氷 (Ice)", Pass::kSpecial, SpecialKind::kIce, 7},
    {engine::MaterialType::kFire, "fire", "炎 (Fire)", Pass::kSpecial, SpecialKind::kFire, 7},
    {engine::MaterialType::kLaser, "laser", "レーザー (Laser)", Pass::kSpecial, SpecialKind::kLaser, 7},
    {engine::MaterialType::kSlimeGel, "slime_gel", "スライムジェル (Slime Gel)", Pass::kSpecial, SpecialKind::kSlimeGel, 7},
    {engine::MaterialType::kShockwave, "shockwave", "地面衝撃波 (Shockwave)", Pass::kSpecial, SpecialKind::kShockwave, 7},
    {engine::MaterialType::kLiquidContact, "liquid_contact", "水/マグマ接触 (Liquid Contact)", Pass::kSpecial, SpecialKind::kLiquidContact, 7},
    {engine::MaterialType::kDamageCrack, "damage_crack", "ダメージ亀裂 (Damage Crack)", Pass::kSpecial, SpecialKind::kDamageCrack, 7},
    {engine::MaterialType::kUpdraft, "updraft", "上昇気流 (Updraft)", Pass::kSpecial, SpecialKind::kUpdraft, 7},
    {engine::MaterialType::kStunBind, "stun_bind", "スタン拘束 (Stun Bind)", Pass::kSpecial, SpecialKind::kStunBind, 7},
    {engine::MaterialType::kCrownUnlock, "crown_unlock", "王冠解放 (Crown Unlock)", Pass::kSpecial, SpecialKind::kCrownUnlock, 7},
    {engine::MaterialType::kPoisonSpore, "poison_spore", "毒胞子 (Poison Spore)", Pass::kSpecial, SpecialKind::kPoisonSpore, 7},
    {engine::MaterialType::kCloud, "cloud", "雲 (Cloud)", Pass::kSpecial, SpecialKind::kCloud, 7},
    {engine::MaterialType::kGatePortal, "gate_portal", "ゲートポータル (Gate Portal)", Pass::kSpecial, SpecialKind::kGatePortal, 7},
    {engine::MaterialType::kStylizedTerrain, "stylized_terrain", "アニメ調地形 (Stylized Terrain)", Pass::kOpaque, SpecialKind::kNone, NoExtraInput},
    {engine::MaterialType::kDashPanel, "legacy_dash_panel", "ダッシュパネル (Dash Panel)", Pass::kOpaque, SpecialKind::kNone, NoExtraInput},
    {engine::MaterialType::kSlimeSoft, "slime_soft", "スライム補正 (Slime Soft)", Pass::kOpaque, SpecialKind::kNone, NoExtraInput},
    {engine::MaterialType::kWindOrb, "wind_orb", "風弾 (Wind Orb)", Pass::kSpecial, SpecialKind::kWindOrb, 7},
    {engine::MaterialType::kPrismCrystal, "prism_crystal", "プリズム結晶 (Prism Crystal)", Pass::kOpaque, SpecialKind::kNone, NoExtraInput},
    {engine::MaterialType::kDecal, "decal", "デカール (Decal)", Pass::kOpaque, SpecialKind::kNone, NoExtraInput},
    {engine::MaterialType::kMeadowTurf, "meadow_turf", "芝生面 (Meadow Turf)", Pass::kOpaque, SpecialKind::kNone, NoExtraInput},
    {engine::MaterialType::kAnimatedGrass, "animated_grass", "揺れる草 (Animated Grass)", Pass::kOpaque, SpecialKind::kNone, NoExtraInput},
    {engine::MaterialType::kAnimatedFoliage, "animated_foliage", "揺れる樹木 (Animated Foliage)", Pass::kOpaque, SpecialKind::kNone, NoExtraInput},
}};
// 番号／IDが未登録なら nullptr。カタログは固定配列なので返す参照は再配置されない。
constexpr const LegacyMaterial* Find(engine::MaterialType type) noexcept {
    for (const auto& material : kLegacyMaterials)
        // 保存時の整数番号が一致した定義だけを返す。
        if (material.type == type) return &material;
    return nullptr;
}
// 保存IDまたは旧番号から定義を探す。未登録ならnullptr。
constexpr const LegacyMaterial* Find(std::string_view id) noexcept {
    for (const auto& material : kLegacyMaterials)
        // 文字列IDが一致した定義だけを返す。
        if (material.id == id) return &material;
    return nullptr;
}
// 未知の旧番号は通常の不透明パスへ分類する。特殊種別が不明な場合は None。
constexpr Pass GetPass(engine::MaterialType type) noexcept {
    const auto* material = Find(type);
    return material ? material->pass : Pass::kOpaque;
}
constexpr bool IsSpecial(engine::MaterialType type) noexcept { return GetPass(type) == Pass::kSpecial; }
constexpr SpecialKind GetSpecialKind(engine::MaterialType type) noexcept {
    const auto* material = Find(type);
    return material ? material->special : SpecialKind::kNone;
}
// 番号の連続性・ID重複・特殊パスとの整合をコンパイル時に検査する。
constexpr bool ValidCatalog() noexcept {
    for (std::size_t i = 0; i < kLegacyMaterials.size(); ++i) {
        // 番号と配列位置がずれる、IDが空、または特殊パスと専用種別が一致しない定義を拒否する。
        if (kLegacyMaterials[i].type != static_cast<engine::MaterialType>(i) || kLegacyMaterials[i].id.empty() ||
            (kLegacyMaterials[i].pass == Pass::kSpecial) != (kLegacyMaterials[i].special != SpecialKind::kNone)) return false;
        for (std::size_t j = 0; j < i; ++j)
            // 先に検査した定義と同じ文字列IDがあれば、同名で別の材質に解決されることを防ぐ。
            if (kLegacyMaterials[j].id == kLegacyMaterials[i].id) return false;
    }
    return true;
}
static_assert(ValidCatalog(), "Legacy material IDs must remain unique and stable");
} // namespace materialRenderPolicy

} // namespace engine
