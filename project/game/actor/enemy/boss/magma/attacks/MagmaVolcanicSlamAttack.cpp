#define NOMINMAX
#include "MagmaVolcanicSlamAttack.h"
#include "game/actor/enemy/boss/magma/EnemyMagmaSlime.Internal.h"

#include <algorithm>
#include <cmath>

using namespace enemyMagmaSlimeImplementation;

void MagmaVolcanicSlamAttack::UpdateWindup(float, const EnemyAttackDefinition& definition, float progress) {
    // 照準した着地点を円で示し、実際の跳躍は発動まで待つ。
    boss_.ShowAttackTelegraphCircle(boss_.lockedTargetPosition_, definition.radius, progress, kWarningColor);
}

void MagmaVolcanicSlamAttack::BeginActive() {
    // 発動ごとに着地済みの印を消し、この跳躍の着地処理を一回だけ実行する。
    impactSpawned_ = false;

    // 跳躍先を最大射程内の地面へ制限し、空中移動の開始点を固定する。
    startPosition_ = boss_.GetTranslate();
    const EnemyAttackDefinition& attack = boss_.GetCurrentAttackDefinition();
    engine::Vector3 toTarget = boss_.lockedTargetPosition_ - startPosition_;
    const float distance = std::sqrt(toTarget.x * toTarget.x + toTarget.z * toTarget.z);

    // 標的までの水平距離が最大射程を超え、方向を計算できる場合にだけ着地点を手前へ寄せる。
    if (distance > attack.maxRange && distance > 0.001f) {
        boss_.lockedTargetPosition_ = startPosition_ + NormalizePlanar(toTarget) * attack.maxRange;
    }

    // 着地点を地面へ落とし、このフレームは通常の接地移動からスクリプトの跳躍へ切り替える。
    endPosition_ = boss_.FindGroundPoint(boss_.lockedTargetPosition_);
    boss_.SetGrounded(false);
    boss_.scriptedMovementThisFrame_ = true;
    boss_.EmitDirectedPreset(attack.activeVfx.empty() ? kChargePreset : attack.activeVfx.c_str(),
                             startPosition_ + engine::Vector3{0.0f, boss_.baseScale_.y * 0.55f, 0.0f}, {0.0f, 1.0f, 0.0f}, 1.46f);
}

void MagmaVolcanicSlamAttack::UpdateActive(float, engine::Vector3& velocity) {
    // 着弾時刻へ軌道を合わせ、同じフレームに本体と衝撃を接地させる。
    const EnemyAttackDefinition& attack = boss_.GetCurrentAttackDefinition();
    const float progress =
        1.0f - std::clamp(boss_.attackTimer_ / (std::max)(boss_.attackStateDuration_, 0.01f), 0.0f, 1.0f);
    constexpr float kImpactProgress = 0.92f;
    // 攻撃の経過率92%を飛行の終点として、着弾前の補間を0～1に正規化します。
    const float flightProgress = std::clamp(progress / kImpactProgress, 0.0f, 1.0f);
    const float travelRate = SmoothStep01(flightProgress);
    engine::Vector3 position = LerpVector3(startPosition_, endPosition_, travelRate);
    position.y += std::sin(flightProgress * kPi) * (6.8f + PlanarDistance(startPosition_, endPosition_) * 0.08f);
    boss_.SetTranslate(position);
    velocity = {0.0f, 0.0f, 0.0f};
    boss_.scriptedMovementThisFrame_ = true;
    boss_.SetGrounded(impactSpawned_);

    // 粒子の間隔が過ぎても、着地直前の進行率90%からは下向きの残光を止める。
    if (boss_.effectTimer_ <= 0.0f && progress < 0.90f) {
        boss_.EmitDirectedPreset(attack.activeVfx.empty() ? magmaAttackVfx::kMortar.defaultName : attack.activeVfx.c_str(),
                                 position + engine::Vector3{0.0f, 0.20f, 0.0f},
                                {-boss_.lockedDirection_.x * 0.22f, -1.0f, -boss_.lockedDirection_.z * 0.22f}, 1.18f);
        boss_.effectTimer_ += 0.058f;
    }

    // 本体を着地点に置いてから、着地の衝撃波と噴火を一度だけ開始する。
    if (progress >= kImpactProgress && !impactSpawned_) {
        ImpactVolcanicSlam();
    }
}

void MagmaVolcanicSlamAttack::ImpactVolcanicSlam() {
    // 水平方向の着地点で接地状態を確定し、衝撃波・残留床・噴火の準備と中央のダメージを処理する。
    impactSpawned_ = true;
    boss_.SetGrounded(true);
    boss_.landingPulseTimer_ = 0.42f;
    const EnemyAttackDefinition& attack = boss_.GetCurrentAttackDefinition();
    boss_.EmitDirectedPreset(attack.impactVfx.empty() ? kSlamBurstPreset : attack.impactVfx.c_str(),
                             endPosition_ + engine::Vector3{0.0f, 0.15f, 0.0f}, {0.0f, 1.0f, 0.0f}, 1.52f);
    boss_.SpawnMagmaPool(endPosition_, (std::max)(1.7f, attack.radius * 0.52f), 3.0f);
    boss_.SpawnSlamRings(endPosition_);

    // 外側の列は中心から離し、角度と時間をずらして内側の柱の隙間から噴き上がるようにする。
    for (std::int32_t ringIndex = 0; ringIndex < 2; ++ringIndex) {
        const float eruptionRadius = ringIndex == 0 ? 3.7f : 6.4f;
        const float angleOffset = ringIndex == 0 ? 0.0f : kPi / 6.0f;

        for (std::int32_t index = 0; index < 6; ++index) {
            const float angle = angleOffset + static_cast<float>(index) * kPi / 3.0f;
            const engine::Vector3 direction = {std::sin(angle), 0.0f, std::cos(angle)};
            boss_.SpawnMagmaPillar(
                endPosition_ + direction * eruptionRadius, 1.15f + static_cast<float>(ringIndex) * 0.18f,
                5.8f + static_cast<float>(ringIndex) * 1.15f, 0.84f,
                static_cast<float>(ringIndex) * 0.13f + static_cast<float>(index) * 0.035f, kVolcanicSlamAttackId);
        }
    }

    // 着地点の中央では、後から広がる波紋とは別に即時のダメージを確認する。
    boss_.DamageTargetAt(endPosition_, (std::max)(2.0f, attack.radius * 0.62f), attack.damage,
                         {boss_.lockedDirection_.x * 6.0f, 8.0f, boss_.lockedDirection_.z * 6.0f}, attack.statusDuration,
                         attack.statusTickInterval, attack.statusTickDamage);
}
