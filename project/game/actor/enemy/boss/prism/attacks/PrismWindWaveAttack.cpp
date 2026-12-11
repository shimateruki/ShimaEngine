#include "game/actor/enemy/boss/prism/EnemyPrismSlime.Internal.h"
#include "game/actor/enemy/boss/prism/attacks/PrismAttackSet.h"

using namespace enemyPrismSlimeImplementation;

// 予兆と発動で使う位置や一度きりの判定を初期化する。
void PrismWindWaveAttack::PrepareWindup(const EnemyAttackDefinition& attack) {
    damageApplied_ = false;

    // 風の中心を射程内に決め、三つの渦を闘技場内の地面に分散させる。
    const float distanceToCircle = std::clamp(boss_.lockedTargetDistance_, 3.2f, (std::max)(3.2f, attack.maxRange));
    const engine::Vector3 windSpellOrigin = boss_.FindGroundPoint(boss_.GetWorldPosition() + boss_.lockedDirection_ * distanceToCircle);
    boss_.windTornadoAge_ = 0.0f;
    const engine::Vector3 right = {boss_.lockedDirection_.z, 0.0f, -boss_.lockedDirection_.x};

    for (std::size_t index = 0; index < boss_.windVortices_.size(); ++index) {
        EnemyPrismSlime::WindVortexVisual& vortex = boss_.windVortices_[index];
        // 最初の渦は原点に置き、2つ目は左後方、残りは右前方へずらす。
        float side = 0.0f;
        float forward = 0.0f;
        if (index == 1) {
            side = -attack.radius * 2.1f;
            forward = -attack.radius * 0.85f;
        } else if (index > 1) {
            side = attack.radius * 2.1f;
            forward = attack.radius * 1.05f;
        }
        engine::Vector3 sample = windSpellOrigin + right * side + boss_.lockedDirection_ * forward;

        // 遭遇制御下では、渦の半径分の余白を取って中心が闘技場の端に寄りすぎないようにする。
        if (boss_.IsEncounterControlled()) {
            const float margin = attack.radius * 0.72f;
            sample.x = std::clamp(sample.x, boss_.encounterBasePosition_.x - kRepositionArenaHalfExtentX + margin,
                                  boss_.encounterBasePosition_.x + kRepositionArenaHalfExtentX - margin);
            sample.z = std::clamp(sample.z, boss_.encounterBasePosition_.z - kRepositionArenaHalfExtentZ + margin,
                                  boss_.encounterBasePosition_.z + kRepositionArenaHalfExtentZ - margin);
        }

        vortex.origin = boss_.FindGroundPoint(sample);
        vortex.position = vortex.origin;
        vortex.direction = {};
        vortex.driftTimer = 0.0f;
        vortex.circle = boss_.CreateSpellEffect(kWindChantSigilEffect);
        vortex.circleGlow = boss_.CreateSpellEffect(kWindChantSigilEffect);
        // 光の部品を生成できた場合、その層を加算合成にする。
        if (vortex.circleGlow)
            vortex.circleGlow->SetBlendMode(engine::BlendMode::kAdd);
        for (auto& effect : vortex.outer)
            effect = boss_.CreateSpellEffect(kPrismWindTornadoOuterEffect);
        for (auto& effect : vortex.inner)
            effect = boss_.CreateSpellEffect(kPrismWindTornadoInnerEffect);
    }
}

// 風を集める粒子を、本体から後ろへ吹かせる。
void PrismWindWaveAttack::UpdateWindup(const EnemyAttackDefinition&, float progress, const engine::Vector3&) {
    // 前の溜め粒子から指定の間隔が過ぎたフレームで発生させる。
    if (boss_.effectTimer_ <= 0.0f) {
        boss_.EmitDirectedPreset(kWindChargePreset, boss_.GetWorldPosition() + engine::Vector3{0.0f, boss_.baseScale_.y * 0.42f, 0.0f},
                           boss_.lockedDirection_ * -1.0f + engine::Vector3{0.0f, 0.16f, 0.0f}, 0.85f + progress * 0.70f);
        boss_.effectTimer_ += 0.07f;
    }
}

// 渦の漂流座標を確定してから、粒子と押し出し判定に反映する。
void PrismWindWaveAttack::UpdateActive(const EnemyAttackDefinition& attack, float deltaTime) {
    // 発動開始からの時間を基準に、渦ごとに移動を始める時刻をずらす。
    boss_.windTornadoAge_ += deltaTime;

    for (std::size_t index = 0; index < boss_.windVortices_.size(); ++index) {
        EnemyPrismSlime::WindVortexVisual& vortex = boss_.windVortices_[index];
        // 渦ごとの始動前と、技の終了間際には漂流座標を進めない。
        if (boss_.windTornadoAge_ <= 0.16f + static_cast<float>(index) * 0.15f ||
            boss_.windTornadoAge_ >= attack.activeDuration - 0.18f)
            continue;
        vortex.driftTimer -= deltaTime;

        // 前の方向を保つ時間が過ぎた渦は、次に漂う水平角度を抽選する。
        if (vortex.driftTimer <= 0.0f) {
            const float angle = NextSummonRandom01(windRandomState_) * kPi * 2.0f;
            vortex.direction = {std::sin(angle), 0.0f, std::cos(angle)};
            vortex.driftTimer += 0.26f;
        }

        // 渦は初期位置を中心とした範囲内で漂わせ、高さは候補位置の地面へ合わせる。
        engine::Vector3 candidate = vortex.position + vortex.direction * (deltaTime * 2.3f);
        engine::Vector3 fromOrigin = candidate - vortex.origin;
        fromOrigin.y = 0.0f;
        const float drift = engine::Math::Length(fromOrigin);
        // 初期位置から漂流半径を超えた候補は、同じ向きのまま半径上へ戻す。
        if (drift > 1.35f)
            candidate = vortex.origin + fromOrigin * (1.35f / drift);
        vortex.position = boss_.FindGroundPoint(candidate);
    }

    // 風の粒子は判定と独立した間隔で出し、間のフレームでは座標の更新だけ進める。
    if (boss_.effectTimer_ <= 0.0f) {
        // 粒子は移動開始時刻を過ぎた渦にだけ出し、更新後の中心に合わせる。
        for (std::size_t index = 0; index < boss_.windVortices_.size(); ++index) {
            if (boss_.windTornadoAge_ < 0.16f + static_cast<float>(index) * 0.15f)
                continue;
            const float orbit = boss_.windTornadoAge_ * 12.0f + static_cast<float>(index) * 2.1f;
            const EnemyPrismSlime::WindVortexVisual& vortex = boss_.windVortices_[index];
            const float radius = index == 0 ? 1.6f : 1.1f;
            const engine::Vector3 origin =
                vortex.position + engine::Vector3{std::cos(orbit) * radius, 0.35f + std::fmod(boss_.windTornadoAge_ * 3.2f, 3.8f),
                                          std::sin(orbit) * radius};
            boss_.EmitDirectedPreset(kWindStreamPreset, origin, engine::Vector3{-std::sin(orbit), 0.75f, std::cos(orbit)},
                               index == 0 ? 1.15f : 0.92f);
            boss_.EmitPreset(kWindDustPreset, vortex.position + engine::Vector3{0.0f, 0.12f, 0.0f});
        }

        boss_.effectTimer_ += 0.09f;
    }

    // 押し出しは先頭の渦が動き始める時刻から、表示用粒子とは別の間隔で適用する。
    if (actionTimer_ <= 0.0f && boss_.windTornadoAge_ >= 0.16f) {
        ApplyWindTornado();
        actionTimer_ = kWindPushInterval;
    }
}

// 予兆の位置に渦を戻し、各渦の中心から発動リングを出す。
void PrismWindWaveAttack::BeginActive(const EnemyAttackDefinition& attack) {
    boss_.windTornadoAge_ = 0.0f;

    for (std::size_t index = 0; index < boss_.windVortices_.size(); ++index) {
        EnemyPrismSlime::WindVortexVisual& vortex = boss_.windVortices_[index];
        vortex.position = vortex.origin;
        vortex.driftTimer = 0.0f;
        boss_.EmitPreset(kWindImpactPreset, vortex.origin + engine::Vector3{0.0f, 0.12f, 0.0f});

        // メッシュ演出を使える場合だけ、渦ごとの半径でリングを作る。
        if (engine::MeshEffectManager* effects = engine::MeshEffectManager::GetInstance()) {
            const float radius = attack.radius * (index == 0 ? 1.0f : 0.72f);
            effects->SpawnEffectAt(kWindRingEffect, vortex.origin + engine::Vector3{0.0f, 0.06f, 0.0f},
                                   {0.0f, 0.0f, 0.0f}, {radius, 1.0f, radius});
        }
    }
}

void PrismWindWaveAttack::ApplyWindTornado() {
    // 標的がいて未命中の場合に、実体化済みの渦から半径に対する中心までの比率が最も小さいものを選ぶ。
    if (!boss_.GetTarget() || damageApplied_) {
        return;
    }

    const EnemyAttackDefinition& attack = boss_.GetCurrentAttackDefinition();
    engine::Vector3 difference{};
    float distance = 0.0f;
    float hitRadius = 0.0f;
    bool hit = false;

    // 渦ごとの立ち上がり時刻を過ぎた候補について、半径と上下方向の範囲を調べる。
    for (std::size_t index = 0; index < boss_.windVortices_.size(); ++index) {
        if (boss_.windTornadoAge_ < 0.16f + static_cast<float>(index) * 0.15f)
            continue;
        const EnemyPrismSlime::WindVortexVisual& vortex = boss_.windVortices_[index];
        engine::Vector3 candidate = boss_.GetTarget()->GetWorldPosition() - vortex.position;
        const float verticalDistance = candidate.y;
        candidate.y = 0.0f;
        const float candidateDistance = engine::Math::Length(candidate);
        const float candidateRadius = attack.radius * (index == 0 ? 1.0f : 0.72f);
        // 当たり範囲内で、最初の候補か、それまでの候補より半径に対する距離が小さい場合に採用する。
        if (candidateDistance <= candidateRadius && verticalDistance >= -0.6f &&
            verticalDistance <= (index == 0 ? 6.2f : 5.0f) &&
            (!hit || candidateDistance / candidateRadius < distance / hitRadius)) {
            difference = candidate;
            distance = candidateDistance;
            hitRadius = candidateRadius;
            hit = true;
        }
    }

    // どの渦の当たり範囲にも入らなければ、外力とダメージは発生しない。
    if (!hit) {
        return;
    }

    // 中心では方向が定まらないため攻撃開始時の向きを使い、外側ほど押し出しを弱めます。
    const engine::Vector3 pushDirection = distance > 0.001f ? NormalizePlanar(difference) : boss_.lockedDirection_;
    const float falloff = 1.0f - std::clamp(distance / (std::max)(hitRadius, 0.1f), 0.0f, 1.0f);

    // 標的が外力を受けられるCharacterなら、ダメージ通知とは別に吹き上げを加える。
    if (Character* character = dynamic_cast<Character*>(boss_.GetTarget())) {
        character->ApplyExternalImpulse(
            {
                pushDirection.x * (13.0f + falloff * 6.0f),
                4.8f + falloff * 2.0f,
                pushDirection.z * (13.0f + falloff * 6.0f),
            },
            0.25f);
    }

    boss_.EmitDirectedPreset(kWindImpactPreset, boss_.GetTarget()->GetWorldPosition() + engine::Vector3{0.0f, 0.72f, 0.0f}, pushDirection,
                       1.25f);

    // 外力とDamageEventは別経路で渡し、既に命中した後は再送しません。
    DamageEvent event;
    event.target = boss_.GetTarget();
    event.attacker = &boss_;
    event.damageAmount = attack.damage;
    event.damageType = DamageType::kPhysical;
    event.knockbackVelocity = {pushDirection.x * 15.0f, 7.0f, pushDirection.z * 15.0f};
    EventManager::GetInstance()->Dispatch(event);
    damageApplied_ = true;
}
