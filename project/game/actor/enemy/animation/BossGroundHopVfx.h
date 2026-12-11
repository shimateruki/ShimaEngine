#pragma once

// BossGroundLocomotionの離着地に合わせる粒子発生。移動状態や攻撃の選択は呼出側が管理する。

#include "GpuParticleManager.h"

// 通常移動の踏み切りと着地に使う短い粉塵。攻撃の予告リングとは別の素材を使う。
namespace bossGroundHopVfx {

inline void EmitPuff(const engine::Vector3& groundPosition, const engine::Vector4& color, float radius, bool landing) {
    engine::GpuParticleManager* particles = engine::GpuParticleManager::GetInstance();
    // GPU粒子サービスがまだ使えない場合は、この回の見た目だけを省く。
    if (!particles || !particles->IsInitialized()) {
        return;
    }
    // 着地と踏み切りでは素材を分け、素材が未読込ならその回の発生を省く。
    const char* presetName = landing ? "shared/player_land_dust" : "player/base/player_jump_dust";
    const auto preset = particles->GetPresets().find(presetName);
    // 選んだ側の素材が未読込なら、代わりの粒子は発生させない。
    if (preset == particles->GetPresets().end()) {
        return;
    }

    // 共有プリセットをコピーして地表の位置・広がり・上向きの勢いだけを今回の発生に合わせる。
    engine::GpuParticleConfig config = preset->second;
    config.emitPos = groundPosition;
    config.emitArea = {radius * 0.55f, 0.04f, radius * 0.55f};
    config.shapeRadius = radius * 0.62f;
    config.emitVelocity = {0.0f, landing ? 0.68f : 0.46f, 0.0f};
    config.velocityVariance = landing ? 2.2f : 1.5f;
    config.emitLife = landing ? 0.48f : 0.34f;
    // 粒子の大きさと色も床の範囲に合わせ、一度だけ発生して透明に消えるようにする。
    const float sizeScale = radius / 1.5f;
    config.baseSize *= sizeScale;
    config.midSize *= sizeScale;
    config.endSize *= sizeScale;
    config.baseColor = color;
    config.midColor = {color.x * 0.85f, color.y * 0.85f, color.z * 0.85f, color.w * 0.55f};
    config.endColor = {color.x * 0.6f, color.y * 0.6f, color.z * 0.6f, 0.0f};
    config.isLooping = false;
    particles->EmitFromConfig(config);
}

} // namespace bossGroundHopVfx
