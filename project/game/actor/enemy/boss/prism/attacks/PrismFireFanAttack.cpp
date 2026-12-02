#include "game/actor/enemy/boss/prism/EnemyPrismSlime.Internal.h"
#include "game/actor/enemy/boss/prism/attacks/PrismAttackSet.h"

using namespace enemyPrismSlimeImplementation;

// 本体に溜め粒子を出し、発動へ近づくほど強める。
void PrismFireFanAttack::UpdateWindup(const EnemyAttackDefinition&, float progress, const engine::Vector3&) {
    // 前の溜め粒子から指定の間隔が過ぎたフレームで発生させる。
    if (boss_.effectTimer_ <= 0.0f) {
        const engine::Vector3 corePosition = boss_.GetWorldPosition() + engine::Vector3{0.0f, boss_.baseScale_.y * 0.48f, 0.0f};
        boss_.EmitDirectedPreset(kFireCastPreset, corePosition, boss_.lockedDirection_, 0.72f + progress * 0.55f);
        boss_.effectTimer_ += 0.085f;
    }
}

// 設定されたシーケンスか固定間隔の発射で、炎の扇射を進める。
void PrismFireFanAttack::UpdateActive(const EnemyAttackDefinition& attack, float deltaTime) {
    // データ駆動の連射を有効にしていれば、固定間隔の発射処理と重ねない。
    if (attack.sequence.enabled) {
        attackSequence_.Update(deltaTime, boss_.MakeSequenceContext());
        return;
    }

    // 発射時刻を複数跨いだフレームでも、固定間隔分の炎弾を順に出す。
    while (actionIndex_ < kFireFanProjectileCount && actionTimer_ <= 0.0f) {
        FireNextFanProjectile();
        ++actionIndex_;
        actionTimer_ += kFireFanInterval;
    }
}

void PrismFireFanAttack::SelectDefinition(float distance) {
    selectedFireFan_ = boss_.SelectFireFanDefinition(distance);
}

void PrismFireFanAttack::PrepareActive(const EnemyAttackDefinition& attack, float& duration) {
    // データ駆動の技が無効なら、ボスの発動時間と固定弾の処理を使う。
    if (!attack.sequence.enabled) {
        return;
    }

    // 詠唱完了を時刻0として再生する。時刻0のイベントを、ボスが発動タイマーを入れ直すより先に処理する。
    duration = (std::max)(duration, attack.sequence.duration);
    attackSequence_.Start(attack, boss_.MakeSequenceContext());
}

// 発動中かどうかはボスで確認済み。データ駆動の連射だけ現在の節を返す。
const char* PrismFireFanAttack::GetSequenceStateLabel() const {
    if (!selectedFireFan_.sequence.enabled) {
        return nullptr;
    }
    return attackSequence_.GetStateLabel();
}

void PrismFireFanAttack::FireNextFanProjectile() {
    // 中央を基準に角度をずらし、同じ攻撃定義から各弾の威力と射程を取る。
    const EnemyAttackDefinition& attack = boss_.GetCurrentAttackDefinition();
    const float centerIndex = static_cast<float>(kFireFanProjectileCount - 1) * 0.5f;
    const float fanAngle = (static_cast<float>(actionIndex_) - centerIndex) * 0.13f;
    engine::Vector3 direction = RotatePlanar(boss_.lockedDirection_, fanAngle);

    engine::Vector3 spawnPosition = boss_.GetWorldPosition() + direction * (boss_.baseScale_.x * 0.48f);
    spawnPosition.y += boss_.baseScale_.y * 0.48f + std::abs(static_cast<float>(actionIndex_) - centerIndex) * 0.10f;
    const float speed = std::clamp(boss_.lockedTargetDistance_ * 1.55f + 4.0f, (std::max)(11.0f, attack.minSpeed),
                                   (std::max)(22.0f, attack.maxSpeed));
    const float lifetime = attack.lifetime > 0.0f ? attack.lifetime : 2.8f;

    BulletManager::GetInstance()->Fire(spawnPosition, direction * speed + engine::Vector3{0.0f, 0.45f, 0.0f}, engine::collisionCategories::Get("enemy_attack"),
                                       engine::collisionCategories::Get("player") | engine::collisionCategories::Get("ground"), "Primitives/sphere", (std::max)(0.42f, attack.radius),
                                       lifetime, MakePrismFireVisual(), attack.damage, MakeBurningStatus(attack),
                                       DamageType::kFire);
    boss_.EmitDirectedPreset(kFireCastPreset, spawnPosition, direction, 1.15f);
}
