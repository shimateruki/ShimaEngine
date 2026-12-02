#include "game/actor/enemy/boss/prism/EnemyPrismSlime.Internal.h"
#include "game/actor/enemy/boss/prism/attacks/PrismAttackSet.h"

using namespace enemyPrismSlimeImplementation;

// 予兆と発動で使う位置や一度きりの判定を初期化する。
void PrismThunderChainAttack::PrepareWindup(const EnemyAttackDefinition&) {
    damageApplied_ = false;
    PrepareThunderPoints();
}

// 蓄電の粒子を本体に出し、発動へ近づくほど間隔を縮める。
void PrismThunderChainAttack::UpdateWindup(const EnemyAttackDefinition&, float progress, const engine::Vector3&) {
    // 前の溜め粒子から指定の間隔が過ぎたフレームで発生させる。
    if (boss_.effectTimer_ <= 0.0f) {
        boss_.EmitPreset(kThunderChargePreset, boss_.GetWorldPosition() + engine::Vector3{0.0f, boss_.baseScale_.y * 0.58f, 0.0f});
        boss_.effectTimer_ += 0.065f - progress * 0.025f;
    }
}

// 落雷時刻を複数跨いだフレームでも、予告済みの雷を順に落とす。
void PrismThunderChainAttack::UpdateActive(const EnemyAttackDefinition&, float) {
    while (actionIndex_ < static_cast<std::int32_t>(thunderStrikePositions_.size()) && actionTimer_ <= 0.0f) {
        StrikeNextThunderPoint();
        ++actionIndex_;
        actionTimer_ += kThunderStrikeInterval;
    }
}

void PrismThunderChainAttack::PrepareThunderPoints() {
    // 開始時の向きに沿って落雷地点を固定し、各地点へ先に予告を出す。
    const EnemyAttackDefinition& attack = boss_.GetAttackDefinition(kThunderChainAttackId);
    const engine::Vector3 origin = boss_.GetWorldPosition();
    const float spacing = (std::max)(2.0f, attack.maxRange / 6.4f);

    for (std::size_t index = 0; index < thunderStrikePositions_.size(); ++index) {
        const float distance = 3.2f + spacing * static_cast<float>(index);
        thunderStrikePositions_[index] = boss_.FindGroundPoint(origin + boss_.lockedDirection_ * distance);

        // 表示用メッシュが使える場合だけ、命中半径に合わせた予告を地面へ出す。
        if (MeshEffectManager* effects = MeshEffectManager::GetInstance()) {
            effects->SpawnEffectAt(kThunderWarningEffect, thunderStrikePositions_[index] + engine::Vector3{0.0f, 0.045f, 0.0f},
                                   {0.0f, std::atan2(boss_.lockedDirection_.x, boss_.lockedDirection_.z), 0.0f},
                                   {attack.radius, 1.0f, attack.radius});
        }
    }
}

void PrismThunderChainAttack::StrikeNextThunderPoint() {
    // 雷の見た目は地面から上へ伸ばし、判定は水平半径と柱の高さで限定する。
    // 予告地点の配列外の番号では雷を出さない。
    if (actionIndex_ < 0 || actionIndex_ >= static_cast<std::int32_t>(thunderStrikePositions_.size())) {
        return;
    }

    const engine::Vector3 groundPosition = thunderStrikePositions_[actionIndex_];
    const float yaw = std::atan2(boss_.lockedDirection_.x, boss_.lockedDirection_.z);
    constexpr float kStrikeHeight = 10.5f;
    engine::Vector3 strikeCenter = groundPosition;
    strikeCenter.y += kStrikeHeight * 0.5f;

    // メッシュ演出が使える場合は、交差する雷柱と地面の着弾跡を重ねる。
    if (MeshEffectManager* effects = MeshEffectManager::GetInstance()) {
        effects->SpawnEffectAt(kThunderBoltEffect, strikeCenter, {kHalfPi, yaw, 0.0f}, {1.15f, 1.18f, 1.15f});
        effects->SpawnEffectAt(kThunderBoltEffect, strikeCenter, {kHalfPi, yaw + kHalfPi, 0.0f}, {0.76f, 1.18f, 0.90f});
        effects->SpawnEffectAt(kThunderCoreEffect, strikeCenter, {0.0f, 0.0f, 0.0f}, {1.18f, 1.18f, 1.18f});
        effects->SpawnEffectAt(kThunderImpactEffect, groundPosition + engine::Vector3{0.0f, 0.055f, 0.0f}, {0.0f, yaw, 0.0f},
                               {1.35f, 1.0f, 1.35f});
        effects->SpawnEffectAt(kThunderScorchEffect, groundPosition + engine::Vector3{0.0f, 0.04f, 0.0f}, {0.0f, yaw, 0.0f});
    }

    boss_.EmitPreset(kThunderImpactPreset, groundPosition + engine::Vector3{0.0f, 0.22f, 0.0f});

    // 標的がいないか今回の連鎖ですでに命中していれば、エフェクトだけで終える。
    if (!boss_.GetTarget() || damageApplied_) {
        return;
    }

    const EnemyAttackDefinition& attack = boss_.GetCurrentAttackDefinition();
    engine::Vector3 difference = boss_.GetTarget()->GetWorldPosition() - groundPosition;
    const float verticalDistance = difference.y;
    difference.y = 0.0f;

    // 標的の位置が水平半径か高さ範囲を外れていればダメージを送らない。
    if (engine::Math::Length(difference) > attack.radius || verticalDistance < -0.6f || verticalDistance > kStrikeHeight) {
        return;
    }

    DamageEvent event;
    event.target = boss_.GetTarget();
    event.attacker = &boss_;
    event.damageAmount = attack.damage;
    event.damageType = DamageType::kElectric;
    event.knockbackVelocity = {boss_.lockedDirection_.x * 8.0f, 7.5f, boss_.lockedDirection_.z * 8.0f};
    EventManager::GetInstance()->Dispatch(event);
    damageApplied_ = true;
}
