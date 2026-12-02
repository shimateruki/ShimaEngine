#pragma once

// EnemyFalseKingSlimeの分割実装で共有する定数・計算。ボス個体の状態や所有物は保持しない。
#define NOMINMAX
#include <cstdint>
#include "game/actor/combat/CombatMath.h"
#include <numbers>
#include "game/actor/enemy/boss/false_king/EnemyFalseKingSlime.h"

#include "CollisionConfig.h"
#include "CollisionManager.h"
#include "Camera.h"
#include "CameraManager.h"
#include "game/system/rules/EventManager.h"
#include "GpuParticleManager.h"
#include "MeshRenderer.h"
#include "EffectObject3D.h"
#include "SceneManager.h"
#include "game/actor/enemy/animation/SlimeBounceAnimator.h"
#include "VfxSequencer.h"
#include "game/scene/gameplay/GamePlayScene.h"
#include "game/crown/CrownFinaleTuning.h"
#ifdef USE_IMGUI
#include "imgui.h"
#endif

#include <algorithm>
#include <cassert>
#include <cmath>

namespace enemyFalseKingSlimeImplementation {
// 予兆と実弾が同じ本数・幅を参照します。幅は中心線からの半幅です。
inline std::int32_t RoyalBeamCount(bool dominion, std::int32_t phase) { return dominion ? 6 : (phase >= 3 ? 4 : 3); }
inline float RoyalBeamHalfWidth(bool dominion, float radius) { return radius * (dominion ? 0.90f : 1.0f); }

// 攻撃プロフィールの ID。JSON 側と一致させます。
inline constexpr const char* kCrownLanceRainAttackId = "crown_lance_rain";
inline constexpr const char* kRoyalShockwaveAttackId = "royal_shockwave";
inline constexpr const char* kKingRushAttackId = "king_rush";
inline constexpr const char* kRoyalCrossAttackId = "royal_cross";
inline constexpr const char* kCrownDominionAttackId = "crown_dominion";
inline constexpr const char* kUmbraFlameAttackId = "umbra_flame";
inline constexpr const char* kAstralReaverAttackId = "astral_reaver";
inline constexpr const char* kNightfallLancesAttackId = "nightfall_lances";

// 攻撃プロフィールには保存しない、第2形態の封印失敗演出用プレビュー ID。
inline constexpr const char* kSealBarragePreviewId = "seal_barrage_preview";

// 魔法陣と攻撃時の VFX 資産名。
inline constexpr const char* kUmbraFlameSigilEffect = "Resources/json/effect/enemy/false_king/effect_false_king_umbra_flame.json";
inline constexpr const char* kUmbraFlameNetworkEffect =
    "Resources/json/effect/enemy/false_king/effect_false_king_umbra_flame_network.json";
inline constexpr const char* kUmbraFlameChargePreset = "enemy/false_king/false_king_umbra_flame_charge";
inline constexpr const char* kUmbraFlameFlamePreset = "enemy/false_king/false_king_umbra_flame_flame";
inline constexpr const char* kAstralReaverOrbEffect = "Resources/json/effect/enemy/false_king/effect_false_king_astral_reaver_orb.json";
inline constexpr const char* kAstralReaverCutterHaloEffect =
    "Resources/json/effect/enemy/false_king/effect_false_king_astral_reaver_cutter_halo.json";
inline constexpr const char* kAstralReaverCutterBladeEffect =
    "Resources/json/effect/enemy/false_king/effect_false_king_astral_reaver_cutter_blade.json";
inline constexpr const char* kAstralReaverCutterArcEffect =
    "Resources/json/effect/enemy/false_king/effect_false_king_astral_reaver_cutter_arc.json";
inline constexpr const char* kAstralReaverRingEffect =
    "Resources/json/effect/enemy/false_king/effect_false_king_astral_reaver_ring.json";
inline constexpr const char* kAstralReaverTrailPreset = "enemy/false_king/false_king_astral_reaver_trail";
inline constexpr const char* kAstralReaverImpactPreset = "enemy/false_king/false_king_astral_reaver_impact";
inline constexpr const char* kNightfallLancesRingEffect =
    "Resources/json/effect/enemy/false_king/effect_false_king_nightfall_lances_ring.json";
inline constexpr const char* kNightfallLancesSkySigilEffect =
    "Resources/json/effect/enemy/false_king/effect_false_king_nightfall_lances_sky_sigil.json";
inline constexpr const char* kCrownTransferPulseEffect =
    "Resources/json/effect/enemy/false_king/effect_false_king_crown_transfer_pulse.json";
inline constexpr const char* kNightfallLancesCoreEffect =
    "Resources/json/effect/enemy/false_king/effect_false_king_nightfall_lances_core.json";
inline constexpr const char* kCrownBarrageSpearModel = "Effects/false_king_shadow_spear";
inline constexpr const char* kNightfallLancesGlowEffect =
    "Resources/json/effect/enemy/false_king/effect_false_king_nightfall_lances_glow.json";
inline constexpr const char* kNightfallLancesShaftEffect =
    "Resources/json/effect/enemy/false_king/effect_false_king_nightfall_lances_shaft.json";
inline constexpr const char* kNightfallGroundArcEffect =
    "Resources/json/effect/enemy/false_king/effect_false_king_nightfall_ground_arc.json";
inline constexpr const char* kNightfallImpactBeamEffect =
    "Resources/json/effect/enemy/false_king/effect_false_king_nightfall_impact_beam.json";
inline constexpr const char* kNightfallImpactLightningEffect =
    "Resources/json/effect/enemy/false_king/effect_false_king_nightfall_impact_lightning.json";
inline constexpr const char* kNightfallLancesChargePreset = "enemy/false_king/false_king_nightfall_lances_charge";
inline constexpr const char* kNightfallLancesTrailPreset = "enemy/false_king/false_king_nightfall_lances_trail";
inline constexpr const char* kNightfallLancesImpactPreset = "enemy/false_king/false_king_nightfall_lances_impact";
inline constexpr const char* kNightfallLancesRimPreset = "enemy/false_king/false_king_nightfall_lances_rim";
inline constexpr const char* kNightfallLancesDissolvePreset = "enemy/false_king/false_king_nightfall_lances_dissolve";

inline constexpr const char* kChargePreset = "enemy/false_king/false_king_charge";

inline constexpr const char* kLanceTrailPreset = "enemy/false_king/false_king_lance_trail";
inline constexpr const char* kLanceImpactPreset = "enemy/false_king/false_king_lance_impact";

inline constexpr const char* kRushWakePreset = "shared/false_king_rush_wake";

inline constexpr const char* kShockwavePreset = "enemy/false_king/false_king_shockwave";
inline constexpr const char* kShockwaveChargeRingPreset = "enemy/false_king/false_king_shockwave_charge_ring";
inline constexpr const char* kShockwaveDustPreset = "enemy/false_king/false_king_shockwave_dust";
inline constexpr const char* kShockwaveCrestPreset = "enemy/false_king/false_king_shockwave_crest";
inline constexpr const char* kShockwaveShardPreset = "enemy/false_king/false_king_shockwave_shard";

inline constexpr const char* kDominionPreset = "enemy/false_king/false_king_dominion";

inline constexpr const char* kAppearanceSequence = "enemy/false_king/false_king_appear_cue";
inline constexpr const char* kPhaseShiftSequence = "enemy/false_king/false_king_phase_shift_cue";
inline constexpr const char* kDominionSequence = "enemy/false_king/false_king_dominion_cue";

// ボス専用の表示モデル。
inline constexpr const char* kCrownLanceModel = "Effects/false_king_crown_lance";
inline constexpr const char* kRoyalShockwaveWallModel = "Effects/false_king_shockwave_wall";
inline constexpr const char* kRoyalBeamModel = "Effects/false_king_royal_beam";
inline constexpr const char* kRushWingsModel = "Effects/false_king_rush_wings";
inline constexpr const char* kDominionSigilModel = "Effects/false_king_dominion_sigil";

// 素材、攻撃間隔、登場演出に共通する調整値。
inline constexpr std::int32_t kEncounterControlledActionMode = 1;


inline constexpr std::int32_t kLaserMaterialType = 12;
inline constexpr std::int32_t kShockwaveMaterialType = 14;
inline constexpr std::int32_t kCrownMaterialType = 19;
inline constexpr std::int32_t kGatePortalMaterialType = 22;
inline constexpr std::int32_t kFireMaterialType = 11;

inline constexpr float kDefaultAppearanceDuration = 1.45f;

inline constexpr float kPi = std::numbers::pi_v<float>;
inline constexpr float kTwoPi = kPi * 2.0f;

inline constexpr float kModelYawOffset = kPi;

inline constexpr float kLanceInterval = 0.13f;
inline constexpr float kDominionLanceInterval = 0.58f;

using combatMath::SmoothStep01;

using combatMath::EaseOutCubic;

using combatMath::NormalizePlanar;

// ゼロベクトルなら fallback を返し、方向ベクトルの正規化を安定させます。
inline engine::Vector3 SafeNormalize(const engine::Vector3& value, const engine::Vector3& fallback) {
    // 長さ0.001以下では方向として扱わず、呼び出し元が渡した代替方向を返す。
    if (engine::Math::Length(value) <= 0.001f) {
        return fallback;
    }
    return engine::Math::Normalize(value);
}

// モデルの指定軸を攻撃方向へ合わせる回転を生成します。
inline engine::Quaternion MakeAxisToDirectionQuaternion(const engine::Vector3& axis, const engine::Vector3& direction) {
    // 軸と進行方向が短すぎる場合も回転を作れるよう、既定の上向きと元の軸を予備にする。
    const engine::Vector3 from = SafeNormalize(axis, {0.0f, 1.0f, 0.0f});
    const engine::Vector3 to = SafeNormalize(direction, from);
    const float dot = std::clamp(engine::Math::Dot(from, to), -1.0f, 1.0f);
    // ほぼ同方向なら回転を掛けない単位クォータニオンを返す。
    if (dot > 0.9999f) {
        return {0.0f, 0.0f, 0.0f, 1.0f};
    }
    // 逆向きでは二方向の外積から回転軸を作れないため、元の軸に直交する軸で半回転する。
    if (dot < -0.9999f) {
        engine::Vector3 perpendicular = engine::Math::Cross(from, {1.0f, 0.0f, 0.0f});
        // 元の軸とX軸がほぼ平行なときは外積が小さいため、Z軸を使って回転軸を作る。
        if (engine::Math::Length(perpendicular) <= 0.001f) {
            perpendicular = engine::Math::Cross(from, {0.0f, 0.0f, 1.0f});
        }
        perpendicular = engine::Math::Normalize(perpendicular);
        return {perpendicular.x, perpendicular.y, perpendicular.z, 0.0f};
    }

    // 通常は外積を回転軸にし、内積から回転量を求める。
    const engine::Vector3 rotationAxis = engine::Math::Cross(from, to);
    const float scale = std::sqrt((1.0f + dot) * 2.0f);
    const float inverseScale = 1.0f / scale;
    return {
        rotationAxis.x * inverseScale,
        rotationAxis.y * inverseScale,
        rotationAxis.z * inverseScale,
        scale * 0.5f,
    };
}

// 素材を共有する術式の描画物に、時刻・姿勢・色を適用する。
inline void PlaceMagicLayer(EffectObject3D* effect, float deltaTime, bool visible, const engine::Vector3& position,
                     const engine::Vector3& rotation, const engine::Vector3& scale, const engine::Vector4& color) {
    // 魔法陣の各層を同じ時刻で更新し、描画前にワールド行列を確定します。
    // 素材を用意できなかった層はスキップし、同じ演出の残りの層は更新できるようにします。
    if (!effect)
        return;
    effect->Update(deltaTime);
    // 素材自身の時間を進めた後に、このフレームの演出位置と色を反映します。
    effect->SetIsVisible(visible);
    effect->SetTranslate(position);
    effect->SetRotation(rotation);
    effect->SetScale(scale);
    effect->SetColor(color);
    effect->UpdateLocalMatrix();
    effect->UpdateWorldMatrix(true);
}

using combatMath::PlanarDistance;

using combatMath::LerpVector3;
} // namespace enemyFalseKingSlimeImplementation
