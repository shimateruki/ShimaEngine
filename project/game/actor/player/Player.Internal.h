#pragma once
#include "engine/graphics/3d/material/MaterialType.h"
#include <cstdint>

// Playerの分割実装から使う、コピー・引き寄せ・シーン参照の内部補助。Playerの代わりに状態を所有しない。
#define NOMINMAX
#include "Player.h"
#include "Easing.h"
#include <numbers>
#include "LightManager.h"
#include "game/actor/player/copy/PlayerCopyAbilityController.h"
#include "game/actor/player/copy/PlayerCopyTypeCatalog.h"
#include "Model.h"
#include "CollisionConfig.h"
#include "engine/utility/math/Math.h"
#include "game/system/rules/EventManager.h"
#include "CameraManager.h"
#include "IMoveStrategy.h"
#include "game/actor/player/state/PlayerState.h"
#include "PostEffect.h"
#include "game/system/progress/GameDataManager.h"
#include "game/system/rules/GameplayStatusManager.h"
#include "SceneManager.h"
#include "game/system/progress/StageManager.h"
#include "WinApp.h"
#include <DebugConsole.h>
#include <algorithm>
#include <CollisionManager.h>
#include "DirectXCommon.h"
#include "BaseEnemy.h"
#include "game/actor/bullet/Bullet.h"
#include "GimmickHookPullBlock.h"
#include "GimmickBreakableBlock.h"
#include "MeshEffectManager.h"
#include "GpuParticleManager.h"
#include <cmath>
#include <unordered_set>

namespace playerImplementation {
inline constexpr float kPi = std::numbers::pi_v<float>;
inline constexpr float kTwoPi = kPi * 2.0f;

inline constexpr float kEnemyMorphDuration = 5.0f;
inline constexpr float kEnemyMorphParticleInterval = 0.12f;

inline constexpr float kEnemyMorphReleaseDuration = 0.42f;
inline constexpr float kEnemyMorphExpiredReleaseDuration = 0.32f;
inline constexpr float kEnemyMorphReleaseBurstTime = 0.11f;
inline constexpr float kEnemyMorphExpiredReleaseBurstTime = 0.075f;

inline constexpr float kAbsorbEffectDuration = 0.24f;
inline constexpr float kAbsorbEffectParticleInterval = 0.035f;

inline constexpr float kPlayerModelYawOffset = kPi;

inline constexpr const char* kPinkSlimeMorphBurstPreset = "player/copy/pink/pink_slime_morph_burst";
inline constexpr const char* kPinkSlimeMorphIdlePreset = "player/copy/pink/pink_slime_morph_glint";
inline constexpr float kPinkSlimeMorphParticleInterval = 0.78f;

inline constexpr const char* kBomberMorphAuraPreset = "player/copy/bomb/player_bomb_morph_aura";
inline constexpr const char* kFireMorphAuraPreset = "player/copy/fire/player_fire_morph_aura";
inline constexpr const char* kWindMorphAuraPreset = "player/copy/wind/player_wind_morph_aura";

inline constexpr const char* kBomberMorphPulseEffectPath = "Resources/json/effect/player/copy/bomb/effect_player_bomb_morph_pulse.json";
inline constexpr const char* kFireMorphPulseEffectPath = "Resources/json/effect/player/copy/fire/effect_player_fire_morph_pulse.json";
inline constexpr const char* kWindMorphPulseEffectPath = "Resources/json/effect/player/copy/wind/effect_player_wind_morph_pulse.json";

inline constexpr float kElectricShockShakeAmount = 0.045f;
inline constexpr const char* kElectricShockAuraEffectPath =
    "Resources/json/effect/shared/effect_thunder_slime_constant_aura.json";

// 描画用の液体には固体Colliderがないため、液面を直接評価します。
// 水面はWaterのうねりを、マグマ上面はMagmaのノイズ変位を基に近似します。値は描画に使う材質設定から取ります。
inline float LiquidWaveHeight(const engine::MeshRenderer::WaterParamForGpu& p, float x, float z, bool magma) {
    // 水の場合は、固定水面かうねる水面かを先に判定する。
    if (!magma) {
        // 穏やかな海はWater.VS.hlslと同じ固定液面で判定します。
        if (p.effectType >= 1.5f)
            return 0.0f;
        // うねる水面は三方向の波を合成し、材質に設定された振幅を掛ける。
        const float s = std::max(p.waveFrequency, 0.1f) / 5.4f;
        const float t = p.time * std::max(p.waveSpeed, 0.0f);
        const float a =
            (x * .065f + z * .024f) * s - t * 1.3f + .75f * std::sin((x * -.011f + z * .017f) * s - t * .31f);
        const float b =
            (x * .041f + z * .025f) * s - t * 1.7f + 1.2f + .55f * std::sin((x * .019f + z * -.009f) * s - t * .23f);
        const float c = (x * -.022f + z * .087f) * s - t * 2.1f + 2.4f;
        auto profile = [](float phase) { return (std::sin(phase) - .18f * std::cos(2.0f * phase)) / 1.18f; };
        return std::max(p.waveHeight, 0.0f) * (.65f * profile(a) + .25f * profile(b) + .10f * profile(c));
    }
    // マグマでは粘性に合わせて進行を遅らせ、流れの方向へ動くノイズを液面の高さに変換します。
    const float viscosity = std::max(p.effectScale, .1f);
    const float t = p.time * std::max(p.waveSpeed, .05f) / (.8f + viscosity * .65f);
    const float s = .04f * std::max(p.waveFrequency, .15f) / (.85f + viscosity * .4f);
    x = x * s + p.flowSpeedX * t * .045f + t * .03f;
    z = z * s + p.flowSpeedY * t * .045f - t * .018f;
    const float ix = std::floor(x), iz = std::floor(z);
    const float fx = x - ix, fz = z - iz;
    const float u = engine::Easing::SmoothStep(fx);
    const float v = engine::Easing::SmoothStep(fz);
    auto noise = [](float nx, float nz) {
        const float n = std::sin(nx * 12.9898f + nz * 78.233f) * 43758.5453123f;
        return n - std::floor(n);
    };
    // 周囲四点のノイズを補間し、波の高さ設定を掛けて基準液面からのずれを返します。
    const float a = noise(ix, iz), b = noise(ix + 1, iz);
    const float c = noise(ix, iz + 1), d = noise(ix + 1, iz + 1);
    return (a + (b - a) * u + (c - a) * v * (1 - u) + (d - b) * u * v - .5f) * std::max(p.waveHeight, 0.0f) * .14f;
}

// 足元の標本点に触れる致死液面を探す。true 時の contactY は触れた液面の最大ワールド高さ。
inline bool FindLethalLiquidSurface(Player& player, float& contactY) {
    auto* manager = engine::SceneManager::GetInstance();
    // シーンが再生中で現在の配置を取得できる場合だけ、致死液面との接触を調べる。
    if (!manager || !manager->IsPlaying() || !manager->GetCurrentScene())
        return false;
    // プレイヤーの最新の姿勢で行列を更新してから、足元の高さと幅を取得する。
    player.UpdateLocalMatrix();
    player.UpdateWorldMatrix();
    const engine::Aabb body = player.GetModelWorldAabb();
    const float cx = (body.min.x + body.max.x) * .5f;
    const float cz = (body.min.z + body.max.z) * .5f;

    // 足元の中央と四方を調べる。四方はモデル幅の30%ずつ中心からずらす。
    const float rx = (body.max.x - body.min.x) * .3f;
    const float rz = (body.max.z - body.min.z) * .3f;
    const engine::Vector3 probes[] = {{cx, body.min.y, cz},
                              {cx - rx, body.min.y, cz - rz},
                              {cx + rx, body.min.y, cz - rz},
                              {cx - rx, body.min.y, cz + rz},
                              {cx + rx, body.min.y, cz + rz}};
    bool touched = false;
    contactY = -1.0e30f;
    for (const auto& owned : manager->GetCurrentScene()->GetObjects()) {
        engine::Object3D* liquid = owned.get();
        // 空の参照、プレイヤー自身、非表示の物体を液面の候補から外す。
        if (!liquid || liquid == &player || !liquid->GetIsVisible())
            continue;
        const auto material = liquid->GetMaterialType();

        // 水材質か、マグマ材質を使う対象ギミック・ステージブロックに絞る。敵や弾のマグマ表現は除く。
        if (material != engine::MaterialType::kWater &&
            !(material == engine::MaterialType::kMagma && (liquid->GetGimmickType() == "MagmaHazard" ||
                                liquid->GetGimmickType() == "LiquidLevel" || liquid->GetModelName() == "Stages/block")))
            continue;
        const auto* renderer = liquid->GetMeshRenderer();
        const auto* params = renderer ? renderer->GetWaterParamData() : nullptr;
        // 波の材質定数を取得できなければ、液面の高さを計算できない。
        if (!params)
            continue;
        const bool isWaterGrid = params->effectType < .5f || (params->effectType >= 1.5f && params->effectType < 2.5f);
        // 水材質でも水面の板を使う種類でなければ、水平な致死液面として扱わない。
        if (material == engine::MaterialType::kWater && !isWaterGrid)
            continue;
        const auto& world = liquid->GetWorldMatrix();

        // 海・溶岩池の水平面を対象にし、傾けた演出用モデルは除外します。
        if (std::abs(world.m[1][0]) > .001f || std::abs(world.m[1][2]) > .001f || world.m[1][1] <= .001f)
            continue;
        // 水面の内外はローカル平面、マグマの内外はワールドのモデル範囲で確認します。
        const engine::Matrix4x4 inverse = engine::Math::Inverse(world);
        const engine::Aabb bounds = liquid->GetModelWorldAabb();
        for (const engine::Vector3& probe : probes) {
            const engine::Vector3 local = engine::Math::Transform(probe, inverse);
            float surface = 0.0f;
            // 水はローカルXZの板と、ワールド高さに足す変位から判定する。
            if (material == engine::MaterialType::kWater) {
                // ローカルの水面板の幅または奥行きから外れる足元点は飛ばす。
                if (std::abs(local.x) > 1.0f || std::abs(local.z) > 1.0f)
                    continue;
                surface = world.m[3][1] + LiquidWaveHeight(*params, probe.x, probe.z, false);
            // マグマはモデル全体のワールドの外接箱と、Yスケールを掛けた変位で調べる。
            } else {
                // マグマのワールド範囲を水平に外れた点は、液面の候補から外す。
                if (probe.x < bounds.min.x || probe.x > bounds.max.x || probe.z < bounds.min.z ||
                    probe.z > bounds.max.z)
                    continue;
                surface = bounds.max.y + LiquidWaveHeight(*params, probe.x, probe.z, true) * world.m[1][1];
            }
            // 波を含む高さへ足元が届いた候補だけ残し、複数候補では最も高い液面を返します。
            if (std::isfinite(surface) && body.min.y <= surface) {
                contactY = std::max(contactY, surface);
                touched = true;
            }
        }
    }
    return touched;
}

// ラジアンの向きを -π～π に折り返す。呼び出し側は有限値を渡す。
inline float NormalizeYaw(float yaw) {
    while (yaw > kPi)
        yaw -= kTwoPi;
    while (yaw < -kPi)
        yaw += kTwoPi;
    return yaw;
}

inline engine::Vector3 GetStableEnemyCarryScale(engine::Object3D* enemy) {
    // 敵の大きな縦横変形だけ体積相当の等方倍率に戻し、運搬姿勢の暴れを抑える。
    if (!enemy) {
        return {1.0f, 1.0f, 1.0f};
    }

    const engine::Vector3 scale = enemy->GetScale();
    // 運んでいる物が敵でなければ、専用の体積補正をせず現在の拡縮を使う。
    if (!dynamic_cast<BaseEnemy*>(enemy)) {
        return scale;
    }

    const float absX = std::abs(scale.x);
    const float absY = std::abs(scale.y);
    const float absZ = std::abs(scale.z);
    const float minScale = (std::min)({absX, absY, absZ});
    const float maxScale = (std::max)({absX, absY, absZ});
    // 極端に細い軸がある場合は比を求めない。最大軸と最小軸の比が1.18未満の場合も補正不要とする。
    if (minScale <= 0.0001f || maxScale / minScale < 1.18f) {
        return scale;
    }

    // 三軸の倍率の積と同じ体積倍率になるよう立方根を取り、各軸に同じ倍率を使います。
    const float stableScale = std::cbrt(absX * absY * absZ);
    return {stableScale, stableScale, stableScale};
}

// Transform が正本にしている Euler／Quaternion を確認して、ラジアンの Euler 角を返す。
inline engine::Vector3 ResolveTransformEuler(const engine::Transform& transform) {
    // オイラー角が優先のTransformでは、その角度を直接使う。
    if (!transform.isQuaternionMaster) {
        return transform.rotate;
    }

    return engine::Math::MatrixToEuler(engine::Math::MakeRotateQuaternionMatrix(transform.quaternion));
}

// 雷のオーラが本体を覆うよう、拡縮から直径と中心の持ち上がりを決めます。
inline void CalculateThunderAuraShape(const engine::Vector3& position, const engine::Vector3& scale, engine::Vector3& center,
                                      float& horizontalDiameter, float& verticalDiameter) {
    const float maxXZ = (std::max)({std::abs(scale.x), std::abs(scale.z), 1.0f});
    const float yScale = (std::max)(std::abs(scale.y), 0.18f);

    horizontalDiameter = (std::max)(2.55f, maxXZ * 1.35f);
    verticalDiameter = (std::max)(0.46f, yScale * 1.28f);

    center = position;
    center.y += (std::max)(0.22f, yScale * 0.43f);
}

// オーラの外周に沿い、位相をずらした位置へ指定個数の電気粒子を出します。
inline void EmitOuterThunderParticles(const engine::Vector3& position, const engine::Vector3& scale, float phase, std::int32_t count,
                                      const char* presetName = "shared/thunder_slime_idle_spark") {
    auto* gpuParticleManager = engine::GpuParticleManager::GetInstance();
    // GPU粒子管理が使えない場合か、個数が正でない場合は生成しない。
    if (!gpuParticleManager || !gpuParticleManager->IsInitialized() || count <= 0) {
        return;
    }

    engine::Vector3 center{};
    float horizontalDiameter = 1.0f;
    float verticalDiameter = 1.0f;
    CalculateThunderAuraShape(position, scale, center, horizontalDiameter, verticalDiameter);

    const float horizontalRadius = horizontalDiameter * 0.52f;
    const float verticalRadius = verticalDiameter * 0.38f;

    for (std::int32_t i = 0; i < count; ++i) {
        const float angle = phase + kTwoPi * static_cast<float>(i) / static_cast<float>(count);
        engine::Vector3 emitPos = center;
        emitPos.x += std::cos(angle) * horizontalRadius;
        emitPos.z += std::sin(angle) * horizontalRadius;
        emitPos.y += std::sin(angle * 1.37f) * verticalRadius;
        gpuParticleManager->Emit(presetName, emitPos);
    }
}

// 雷コピーへ切り替えたときの外周粒子を、固定位相の四点から出します。
inline void EmitThunderMorphBurst(const engine::Vector3& position, const engine::Vector3& scale) {
    EmitOuterThunderParticles(position, scale, 0.35f, 4);
}

inline void EmitCopyMorphPreset(const char* presetName, const engine::Vector3& position) {
    auto* gpuParticleManager = engine::GpuParticleManager::GetInstance();
    // 粒子管理を取得でき、初期化済みの場合だけ、変身プリセットを発生させる。
    if (gpuParticleManager && gpuParticleManager->IsInitialized()) {
        gpuParticleManager->Emit(presetName, position);
    }
}

inline void SpawnCopyMorphPulse(const char* effectPath, const engine::Vector3& position,
                                const engine::Vector3& scale = {1.0f, 1.0f, 1.0f}) {
    auto* meshEffects = engine::MeshEffectManager::GetInstance();
    // メッシュ効果の管理を取得できる場合だけ、指定した拡縮でパルスを発生させる。
    if (meshEffects) {
        meshEffects->SpawnEffectAt(effectPath, position, {0.0f, 0.0f, 0.0f}, scale);
    }
}

} // namespace playerImplementation

