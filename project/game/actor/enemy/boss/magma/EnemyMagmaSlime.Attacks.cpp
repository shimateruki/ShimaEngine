#define NOMINMAX
#include <cstdint>
#include "game/actor/combat/CombatGroundQuery.h"
#include "game/actor/combat/CombatMath.h"
#include "game/actor/enemy/boss/magma/EnemyMagmaSlime.Internal.h"
#include "game/actor/enemy/boss/core/BossChantVisual.h"

#include "CollisionConfig.h"
#include "CollisionManager.h"
#include "game/system/rules/EventManager.h"
#include "GpuParticleManager.h"
#include "MeshRenderer.h"
#include "SceneManager.h"
#include "game/actor/enemy/animation/SlimeBounceAnimator.h"
#include "game/actor/enemy/animation/BossGroundHopVfx.h"
#include "VfxSequencer.h"

#include <algorithm>
#include <cassert>
#include <cmath>

using namespace enemyMagmaSlimeImplementation;

void EnemyMagmaSlime::UpdateMagmaBlobs(float deltaTime) {
    // 二次ベジエ曲線で弾を飛ばし、終点へ達した一度だけ着弾処理を行う。
    // 飛行中の弾がなければ攻撃設定の取得と走査を省く。
    if (magmaBlobs_.empty()) {
        return;
    }

    // 攻撃状態が次の技へ移っても、飛行中の溶岩弾は溶岩弾の設定を使う。
    const auto& attack = GetAttackDefinition(kMagmaMortarAttackId);
    const char* trailPreset = magmaAttackVfx::kMortar.Resolve(&attack);
    auto blob = magmaBlobs_.begin();

    while (blob != magmaBlobs_.end()) {
        // 対応する表示部品を失った弾は、着弾処理へ渡さず一覧から除く。
        if (!blob->visual) {
            blob = magmaBlobs_.erase(blob);
            continue;
        }

        // 弾の軌道と回転・変形を同じ経過秒数で進める。
        blob->age += (std::max)(deltaTime, 0.0f);
        const float progress = std::clamp(blob->age / (std::max)(blob->flightDuration, 0.01f), 0.0f, 1.0f);
        const float inverse = 1.0f - progress;
        // 始点・制御点・着地点を二次ベジェの重みで合成します。制御点は軌道の膨らみを決めます。
        engine::Vector3 position = blob->start * (inverse * inverse) + blob->control * (2.0f * inverse * progress) +
                           blob->target * (progress * progress);
        blob->spin += deltaTime * (7.0f + progress * 3.0f);
        const float pulse = 1.0f + std::sin(blob->age * 18.0f) * 0.075f;
        blob->visual->SetTranslate(position);
        blob->visual->SetRotation({blob->spin * 0.72f, blob->spin, blob->spin * 0.36f});
        blob->visual->SetScale({0.96f * pulse, 0.96f / pulse, 0.96f * pulse});
        blob->visual->SetColor({1.0f, 0.12f + progress * 0.10f, 0.006f, 0.98f});
        blob->visual->Update(deltaTime);
        blob->visual->UpdateWorldMatrix(true);

        // 経過秒を発生間隔で割った余りがこのフレーム時間より小さい場合に、弾の進行方向と逆へ軌跡を出す。
        if (std::fmod(blob->age, kMortarTrailInterval) < deltaTime) {
            EmitDirectedPreset(trailPreset, position, NormalizePlanar(blob->target - blob->start) * -1.0f, 1.1f);
        }

        // 着弾で床とダメージを発生させたら、その弾は一覧から除く。
        if (progress >= 1.0f && !blob->impacted) {
            ImpactMagmaBlob(*blob);
            blob->impacted = true;
        }

        // 着弾処理を済ませた弾は、次回の更新で二重に処理しないよう取り除く。
        if (blob->impacted) {
            blob = magmaBlobs_.erase(blob);
            continue;
        }

        ++blob;
    }
}

void EnemyMagmaSlime::ImpactMagmaBlob(MagmaBlob& blob) {
    // 着弾時の即時ダメージと、後から残るマグマ床を別々に発生させる。
    const EnemyAttackDefinition& attack = GetAttackDefinition(kMagmaMortarAttackId);
    const char* impactPreset = attack.impactVfx.empty() ? kImpactPreset : attack.impactVfx.c_str();
    EmitDirectedPreset(impactPreset, blob.target + engine::Vector3{0.0f, 0.12f, 0.0f}, {0.0f, 1.0f, 0.0f}, 1.48f);
    SpawnMagmaPool(blob.target, (std::max)(1.05f, attack.radius * 0.58f), 2.85f);
    DamageTargetAt(blob.target, attack.radius, attack.damage,
                   {lockedDirection_.x * 4.0f, 5.4f, lockedDirection_.z * 4.0f}, attack.statusDuration,
                   attack.statusTickInterval, attack.statusTickDamage);
}

void EnemyMagmaSlime::SpawnMagmaPool(const engine::Vector3& position, float radius, float lifetime) {
    // 地面の高さを取得し、薄い円盤と継続ダメージの中心を同じ位置に置く。
    MagmaPool pool;
    pool.visual = CreateMagmaVisual("MagmaSlime_Pool_" + std::to_string(magmaPools_.size()), "Primitives/cylinder",
                                    engine::MaterialType::kMagma, {1.0f, 0.13f, 0.005f, 0.86f}, 2.2f);
    // 床の見た目を作れなければ、ダメージを持つ床も登録しない。
    if (!pool.visual) {
        return;
    }

    pool.position = FindGroundPoint(position);
    pool.position.y += 0.055f;
    pool.radius = radius;
    pool.lifetime = lifetime;
    // 床の最初の命中確認を待機なしで始め、小さく表示して更新一覧へ渡す。
    pool.damageTimer = 0.0f;
    pool.visual->SetTranslate(pool.position);
    pool.visual->SetScale({radius * 0.32f, 0.045f, radius * 0.32f});
    pool.visual->UpdateWorldMatrix(true);
    magmaPools_.push_back(std::move(pool));
}

void EnemyMagmaSlime::UpdateMagmaPools(float deltaTime) {
    // 着弾後に残る床を広げ、立ち上がり・継続命中・消失を別々の時刻で更新する。
    auto pool = magmaPools_.begin();

    while (pool != magmaPools_.end()) {
        // 表示部品がなくなった床は、ダメージを残さず一覧から除く。
        if (!pool->visual) {
            pool = magmaPools_.erase(pool);
            continue;
        }

        // 出現時は短時間で半径を広げ、寿命の終盤は色を薄くする。
        pool->age += (std::max)(deltaTime, 0.0f);
        pool->damageTimer -= deltaTime;
        const float appear = EaseOutCubic(std::clamp(pool->age / 0.28f, 0.0f, 1.0f));
        const float fade = std::clamp((pool->lifetime - pool->age) / 0.62f, 0.0f, 1.0f);
        const float ripple = 1.0f + std::sin(pool->age * 4.8f) * 0.035f;
        pool->visual->SetScale({
            pool->radius * appear * ripple,
            0.055f,
            pool->radius * appear / ripple,
        });
        pool->visual->SetRotationY(pool->age * 0.26f);
        pool->visual->SetColor({1.0f, 0.11f + ripple * 0.05f, 0.004f, 0.82f * fade});
        pool->visual->SetIsVisible(fade > 0.01f);
        pool->visual->Update(deltaTime);
        pool->visual->UpdateWorldMatrix(true);

        // 再命中までの待ち時間を過ぎて標的がいる場合、床からの上下差と水平距離の両方を確認する。
        if (pool->damageTimer <= 0.0f && GetTarget()) {
            const engine::Vector3 targetPosition = GetTarget()->GetWorldPosition();
            // 高さの許容差内にいて、円の半径に0.55を足した距離内のときは床ダメージを発生させる。
            if (std::abs(targetPosition.y - pool->position.y) <= kPoolVerticalTolerance &&
                PlanarDistance(targetPosition, pool->position) <= pool->radius + 0.55f) {
                DamageTargetAt(pool->position, pool->radius + 0.55f, 0.55f, {0.0f, 2.2f, 0.0f}, 2.2f, 0.55f, 0.22f);
                pool->damageTimer = kPoolDamageInterval;
            }
        }

        // 寿命が切れた床は描画・判定の走査から外す。
        if (pool->age >= pool->lifetime) {
            pool = magmaPools_.erase(pool);
            continue;
        }

        ++pool;
    }
}

// 突進の起点・終点を地面にそろえ、進行方向と初期の炎を準備する。
void EnemyMagmaSlime::SpawnSlamRings(const engine::Vector3& position) {
    // 三つの波紋の開始をずらし、後から出る波紋ほど大きい終点半径まで広げる。
    const EnemyAttackDefinition& attack = GetCurrentAttackDefinition();
    constexpr std::array<float, 3> kDelays = {0.0f, 0.14f, 0.29f};

    for (std::size_t index = 0; index < kDelays.size(); ++index) {
        MagmaRing ring;
        ring.visual = CreateMagmaVisual("MagmaSlime_Shockwave_" + std::to_string(index), "Primitives/cylinder",
                                        engine::MaterialType::kShockwave, {1.0f, 0.22f, 0.015f, 0.82f}, 2.4f);
        // 波紋を表示する部品が作れなければ、その一波を登録しない。
        if (!ring.visual) {
            continue;
        }

        ring.position = FindGroundPoint(position);
        ring.position.y += 0.065f + static_cast<float>(index) * 0.012f;
        ring.delay = kDelays[index];
        ring.lifetime = 0.72f + static_cast<float>(index) * 0.06f;
        ring.startRadius = 0.75f + static_cast<float>(index) * 0.25f;
        ring.endRadius = (std::max)(6.5f, attack.radius * 1.65f) + static_cast<float>(index) * 1.35f;
        ring.previousRadius = ring.startRadius;
        ring.visual->SetTranslate(ring.position);
        ring.visual->SetScale({ring.startRadius, 0.055f, ring.startRadius});
        ring.visual->SetIsVisible(index == 0);
        ring.visual->UpdateWorldMatrix(true);
        magmaRings_.push_back(std::move(ring));
    }
}

void EnemyMagmaSlime::UpdateMagmaRings(float deltaTime) {
    // 前フレームと現在の半径の間を通過した相手だけに一度命中させる。
    auto ring = magmaRings_.begin();

    while (ring != magmaRings_.end()) {
        // 表示部品を失った波紋は、半径の判定を残さず取り除く。
        if (!ring->visual) {
            ring = magmaRings_.erase(ring);
            continue;
        }

        ring->age += (std::max)(deltaTime, 0.0f);
        const float localAge = ring->age - ring->delay;

        // 遅延中は輪を動かさず、判定も始めない。
        if (localAge < 0.0f) {
            ++ring;
            continue;
        }

        const float progress = std::clamp(localAge / (std::max)(ring->lifetime, 0.01f), 0.0f, 1.0f);
        const float radius = engine::Math::Lerp(ring->startRadius, ring->endRadius, EaseOutCubic(progress));
        const float thickness = 0.16f + (1.0f - progress) * 0.09f;
        ring->visual->SetIsVisible(progress < 1.0f);
        ring->visual->SetScale({radius, thickness, radius});
        ring->visual->SetRotationY(ring->age * 0.72f);
        ring->visual->SetColor({1.0f, 0.16f + (1.0f - progress) * 0.20f, 0.01f, (1.0f - progress) * 0.84f});
        ring->visual->Update(deltaTime);
        ring->visual->UpdateWorldMatrix(true);

        // 標的がいてこの波紋が未命中なら、前回半径と現在半径の間に当たり幅を加えて判定する。
        if (!ring->hitTarget && GetTarget()) {
            const float targetDistance = PlanarDistance(GetTarget()->GetWorldPosition(), ring->position);
            const float hitPadding = GetTarget()->GetCollisionRadius() + 0.72f;
            // 水平距離が波紋の通過帯と重なり、高さの差が3以内のときだけ命中とする。
            if (targetDistance >= ring->previousRadius - hitPadding && targetDistance <= radius + hitPadding &&
                std::abs(GetTarget()->GetWorldPosition().y - ring->position.y) <= 3.0f) {
                const EnemyAttackDefinition& attack = GetAttackDefinition(kVolcanicSlamAttackId);
                const engine::Vector3 knockbackDirection = NormalizePlanar(GetTarget()->GetWorldPosition() - ring->position);
                DamageEvent event;
                event.target = GetTarget();
                event.attacker = this;
                event.damageAmount = attack.damage * 0.34f;
                event.damageType = DamageType::kFire;
                event.knockbackVelocity = {
                    knockbackDirection.x * 6.0f,
                    4.8f,
                    knockbackDirection.z * 6.0f,
                };

                event.statusEffect = MakeBurningStatus(attack.statusDuration, attack.statusTickInterval,
                                                       attack.statusTickDamage, attack.statusVfx);
                EventManager::GetInstance()->Dispatch(event);
                ring->hitTarget = true;
            }
        }

        // 次のフレームで広がった分だけを試せるよう、現在半径を保存する。
        ring->previousRadius = radius;

        // 最大半径まで広がった波紋は、最後の判定を終えてから取り除く。
        if (progress >= 1.0f) {
            ring = magmaRings_.erase(ring);
            continue;
        }

        ++ring;
    }
}

void EnemyMagmaSlime::SpawnMagmaPillar(const engine::Vector3& position, float radius, float height, float lifetime, float delay,
                                       const char* attackId) {
    // 噴出遅延と攻撃 ID を柱ごとに保持し、着地衝撃と通常噴火で威力を分ける。
    MagmaPillar pillar;
    pillar.visual = CreateMagmaVisual("MagmaSlime_Eruption_" + std::to_string(magmaPillars_.size()), "Primitives/plane",
                                      engine::MaterialType::kFire, {1.0f, 0.18f, 0.012f, 0.94f}, 2.8f);
    // 炎柱の表示を作れない場合は、噴出や命中の記録も残さない。
    if (!pillar.visual) {
        return;
    }

    // 地面から少し浮かせた位置を基準に、ワールド単位の半径と高さ、秒単位の寿命と遅延を保存する。
    pillar.position = FindGroundPoint(position);
    pillar.position.y += 0.04f;
    pillar.radius = radius;
    pillar.height = height;
    pillar.lifetime = lifetime;
    pillar.delay = delay;
    pillar.attackId = attackId ? attackId : kEruptionFieldAttackId;
    pillar.particleTimer = 0.0f;
    pillar.visual->SetTranslate(pillar.position);
    pillar.visual->SetScale({0.01f, 0.01f, 0.01f});
    pillar.visual->SetIsVisible(delay <= 0.0f);
    pillar.visual->UpdateWorldMatrix(true);
    magmaPillars_.push_back(std::move(pillar));
}

void EnemyMagmaSlime::UpdateMagmaPillars(float deltaTime) {
    // 遅延を過ぎた柱に点火し、見た目の立ち上がりと命中を合わせる。
    auto pillar = magmaPillars_.begin();

    while (pillar != magmaPillars_.end()) {
        // 表示部品がなくなった柱は、その後に発生する床やダメージを残さず取り除く。
        if (!pillar->visual) {
            pillar = magmaPillars_.erase(pillar);
            continue;
        }

        pillar->age += (std::max)(deltaTime, 0.0f);
        const float localAge = pillar->age - pillar->delay;

        // 柱ごとの待機時間が残る間は表示せず、噴出と命中も始めない。
        if (localAge < 0.0f) {
            ++pillar;
            continue;
        }

        // 柱の立ち上がりに合わせ、一度だけ噴出粒子とその場に残る床を作る。
        if (!pillar->burstSpawned) {
            EmitDirectedPreset(kGeyserBurstPreset, pillar->position, {0.0f, 1.0f, 0.0f},
                               1.20f + pillar->height * 0.035f);
            SpawnMagmaPool(pillar->position, pillar->radius * 0.82f, 2.45f);
            pillar->burstSpawned = true;
        }

        // 伸びてから縮むまでの高さを求め、根元が地面につくように中心の高さを変える。
        const float progress = std::clamp(localAge / (std::max)(pillar->lifetime, 0.01f), 0.0f, 1.0f);
        // 柱は寿命の最初の14%で伸び、最後の24%で縮みます。どちらも柱の寿命に対する割合です。
        const float rise = SmoothStep01(progress / 0.14f);
        const float fall = SmoothStep01((1.0f - progress) / 0.24f);
        const float envelope = (std::min)(rise, fall);
        const float activeHeight = (std::max)(0.16f, pillar->height * envelope);
        const float halfHeight = activeHeight * 0.5f;
        const float radiusPulse = 0.92f + std::sin(localAge * 19.0f) * 0.08f;
        pillar->visual->SetTranslate(pillar->position + engine::Vector3{0.0f, halfHeight, 0.0f});
        pillar->visual->SetScale({halfHeight, halfHeight, halfHeight});
        pillar->visual->SetColor({1.0f, 0.12f + envelope * 0.13f, 0.006f, 0.62f + envelope * 0.34f});
        pillar->visual->SetIsVisible(envelope > 0.015f);

        // 材質の描画パラメーターが取得できれば、現在の柱の高さに対して炎の幅と流れを補正する。
        if (engine::MeshRenderer* renderer = pillar->visual->GetMeshRenderer()) {
            if (engine::MeshRenderer::WaterParamForGpu* fire = renderer->GetWaterParamData()) {
                fire->effectScaleX = std::clamp((pillar->radius * 2.0f * radiusPulse) / activeHeight, 0.18f, 2.6f);
                fire->effectScaleY = 1.0f;
                fire->flowSpeedX = std::sin(localAge * 2.2f) * 0.16f;
                fire->flowSpeedY = 1.04f;
            }
        }

        pillar->visual->Update(deltaTime);
        pillar->visual->UpdateWorldMatrix(true);

        // 火の粉の間隔を過ぎ、柱の高さ係数が0.18を超える間だけ、柱の中ほどから火の粉を出す。
        pillar->particleTimer -= deltaTime;

        if (pillar->particleTimer <= 0.0f && envelope > 0.18f) {
            EmitDirectedPreset(kGeyserStreamPreset, pillar->position + engine::Vector3{0.0f, activeHeight * 0.56f, 0.0f},
                               {0.0f, 1.0f, 0.0f}, 0.72f + envelope * 0.54f);
            pillar->particleTimer += 0.075f;
        }

        // 柱の高さ係数が0.62以上に達した最初のフレームで一度だけ判定し、着地に伴う柱と通常の噴火でダメージ倍率を分ける。
        if (!pillar->damageApplied && envelope >= 0.62f) {
            const EnemyAttackDefinition& attack = GetAttackDefinition(pillar->attackId);
            engine::Vector3 knockbackDirection =
                GetTarget() ? NormalizePlanar(GetTarget()->GetWorldPosition() - pillar->position) : lockedDirection_;
            const float damageScale = pillar->attackId == kVolcanicSlamAttackId ? 0.28f : 0.78f;
            DamageTargetAt(pillar->position, pillar->radius + (GetTarget() ? GetTarget()->GetCollisionRadius() : 0.0f),
                           attack.damage * damageScale,
                           {knockbackDirection.x * 4.2f, 8.2f, knockbackDirection.z * 4.2f}, attack.statusDuration,
                           attack.statusTickInterval, attack.statusTickDamage);
            pillar->damageApplied = true;
        }

        // 寿命を過ぎた柱を描画と命中の対象から外す。
        if (progress >= 1.0f) {
            pillar = magmaPillars_.erase(pillar);
            continue;
        }

        ++pillar;
    }
}

void EnemyMagmaSlime::UpdateMagmaSurges(float deltaTime) {
    // 波頭と地表面を同じ曲線上で動かし、接触判定は高さと水平距離を両方確認する。
    const EnemyAttackDefinition& attack = GetAttackDefinition(kLavaSpiralAttackId);
    auto surge = magmaSurges_.begin();

    while (surge != magmaSurges_.end()) {
        // 溶岩面が失われた波は、見えないまま命中しないよう取り除く。
        if (!surge->visual) {
            surge = magmaSurges_.erase(surge);
            continue;
        }

        surge->age += (std::max)(deltaTime, 0.0f);
        const float localAge = surge->age - surge->delay;

        // 波ごとの待機時間が残っている間は、出現も移動も始めない。
        if (localAge < 0.0f) {
            ++surge;
            continue;
        }

        // 移動距離と向きを個別に補間し、傾斜でも毎フレーム地表へ置き直す。
        const float progress = std::clamp(localAge / (std::max)(surge->lifetime, 0.01f), 0.0f, 1.0f);
        const float baseAngle = std::atan2(surge->direction.x, surge->direction.z);
        const float curvedAngle = baseAngle + surge->curveAmount * SmoothStep01(progress);
        const engine::Vector3 curvedDirection = {std::sin(curvedAngle), 0.0f, std::cos(curvedAngle)};
        const float distance = EaseOutCubic(progress) * surge->maxDistance;
        engine::Vector3 position = FindGroundPoint(surge->origin + curvedDirection * distance);
        position.y += 0.075f;
        const float fade = std::clamp((1.0f - progress) / 0.18f, 0.0f, 1.0f);
        const float pulse = 1.0f + std::sin(localAge * 21.0f) * 0.12f;
        surge->visual->SetTranslate(position);
        surge->visual->SetRotationY(curvedAngle);
        surge->visual->SetScale({
            surge->radius * (2.35f + progress * 0.34f) * pulse,
            0.22f + (1.0f - progress) * 0.12f,
            surge->radius * 1.72f / pulse,
        });
        surge->visual->SetColor({1.0f, 0.10f + (1.0f - progress) * 0.15f, 0.003f, 0.98f * fade});
        surge->visual->SetIsVisible(progress < 1.0f);
        surge->visual->Update(deltaTime);
        surge->visual->UpdateWorldMatrix(true);

        // 波頭の炎があれば、溶岩面の現在位置の上へずらして同じ曲線上を進める。
        if (surge->crestVisual) {
            const float crestScale = surge->radius * (1.34f + (1.0f - progress) * 0.30f) * pulse;
            surge->crestVisual->SetTranslate(position - curvedDirection * (surge->radius * 0.12f) +
                                             engine::Vector3{0.0f, surge->radius * (0.48f + (1.0f - progress) * 0.12f), 0.0f});
            surge->crestVisual->SetScale({crestScale * 1.26f, crestScale * 0.86f, crestScale * 1.26f});
            surge->crestVisual->SetColor({
                1.0f,
                0.16f + (1.0f - progress) * 0.14f,
                0.008f,
                0.58f * fade + (1.0f - progress) * 0.24f,
            });
            surge->crestVisual->SetIsVisible(progress < 1.0f);

            // 波頭の描画パラメーターが取得できる場合は、曲がり方に合わせて炎の流れを調整する。
            if (engine::MeshRenderer* renderer = surge->crestVisual->GetMeshRenderer()) {
                if (engine::MeshRenderer::WaterParamForGpu* fire = renderer->GetWaterParamData()) {
                    fire->flowSpeedX = surge->curveAmount * 0.42f;
                    fire->flowSpeedY = 0.92f;
                    fire->effectIntensity = 1.48f + (1.0f - progress) * 0.24f;
                }
            }

            surge->crestVisual->Update(deltaTime);
            surge->crestVisual->UpdateWorldMatrix(true);
        }

        surge->trailTimer -= deltaTime;

        // 軌跡の間隔を過ぎ、寿命の92%未満なら後方へ粒子を出す。
        if (surge->trailTimer <= 0.0f && progress < 0.92f) {
            EmitDirectedPreset(kSpiralTrailPreset, position, curvedDirection * -1.0f + engine::Vector3{0.0f, 0.28f, 0.0f},
                               0.92f + progress * 0.38f);
            surge->trailTimer += 0.065f;
        }

        // 未命中で標的がいる場合、波頭からの高さと水平距離が両方範囲内なら命中させる。
        if (!surge->hitTarget && GetTarget() &&
            std::abs(GetTarget()->GetWorldPosition().y - position.y) <= kPoolVerticalTolerance &&
            PlanarDistance(GetTarget()->GetWorldPosition(), position) <= surge->radius + GetTarget()->GetCollisionRadius()) {
            DamageTargetAt(position, surge->radius + GetTarget()->GetCollisionRadius(), attack.damage * 0.52f,
                           {curvedDirection.x * 6.8f, 4.8f, curvedDirection.z * 6.8f}, attack.statusDuration,
                           attack.statusTickInterval, attack.statusTickDamage);
            surge->hitTarget = true;
        }

        // 寿命に達した波だけ終了する。残留床の対象で未生成の波は、床を置いてから取り除く。
        if (progress >= 1.0f) {
            if (surge->leavesPool && !surge->poolSpawned) {
                SpawnMagmaPool(position, surge->radius * 0.78f, 2.25f);
                surge->poolSpawned = true;
            }

            surge = magmaSurges_.erase(surge);
            continue;
        }

        ++surge;
    }
}

// 中央を照準方向の射程内に置き、3本の外周柱を120度間隔で地面へ投影する。
void EnemyMagmaSlime::UpdateMagmaFlood(float deltaTime) {
    // 見た目が立ち上がったセルだけ命中対象とし、全セルでダメージ間隔を共有する。
    const EnemyAttackDefinition& attack = GetAttackDefinition(kMagmaFloodAttackId);
    floodDamageTimer_ = (std::max)(0.0f, floodDamageTimer_ - deltaTime);

    for (auto cell = magmaFloodCells_.begin(); cell != magmaFloodCells_.end();) {
        cell->age += (std::max)(0.0f, deltaTime);
        const float localAge = cell->age - cell->delay;

        // セルの待機時間が残る間は、発生・表示・命中を始めない。
        if (localAge < 0.0f) {
            ++cell;
            continue;
        }

        // 発生時の飛沫はセルごとに一度だけ出し、指定したセルには後から残る床も置く。
        if (!cell->burstSpawned) {
            EmitDirectedPreset(magmaAttackVfx::kFlood.Resolve(&attack), cell->position, cell->direction + engine::Vector3{0.0f, 0.72f, 0.0f}, 1.2f);

            if (cell->leavesPool) {
                SpawnMagmaPool(cell->position, cell->radius * 0.82f, 2.75f);
            }

            cell->burstSpawned = true;
        }

        // 土台の幅を広げ、波が弱まるにつれて持ち上がりと明るさを落とす。
        const float appear = SmoothStep01(std::clamp(localAge / 0.22f, 0.0f, 1.0f));
        const float fade = std::clamp((cell->lifetime - localAge) / 0.38f, 0.0f, 1.0f);
        const float surge = std::exp(-localAge * 3.2f);
        const float pulse = 1.0f + std::sin(localAge * 5.0f) * 0.035f;
        const float yaw = std::atan2(cell->direction.x, cell->direction.z);
        cell->surface->SetTranslate(cell->position + engine::Vector3{0.0f, 0.18f * appear, 0.0f});
        cell->surface->SetRotationY(yaw);
        cell->surface->SetScale(
            {cell->radius * 1.12f * appear * pulse, 0.16f + 0.12f * surge, cell->radius * 1.15f * appear / pulse});
        cell->surface->SetColor({0.77f, 0.09f + 0.07f * surge, 0.004f, 0.90f * fade});
        cell->surface->SetIsVisible(appear > 0.01f && fade > 0.01f);
        cell->surface->Update(deltaTime);
        cell->surface->UpdateWorldMatrix(true);

        // 波頭を生成できたセルでは、土台の前方に波頭を置いて別々に変形させる。
        if (cell->crest) {
            cell->crest->SetTranslate(cell->position + cell->direction * (cell->radius * 0.52f) +
                                      engine::Vector3{0.0f, 0.35f + surge * 0.55f, 0.0f});
            cell->crest->SetScale(
                {cell->radius * 0.95f * appear, (0.23f + surge * 0.45f) * appear, cell->radius * 0.70f * appear});
            cell->crest->SetColor({1.0f, 0.25f, 0.02f, 0.82f * fade * appear});
            cell->crest->SetIsVisible(appear > 0.02f && fade > 0.01f);
            cell->crest->Update(deltaTime);
            cell->crest->UpdateWorldMatrix(true);
        }

        // 再命中の待ち時間がなく、セルが十分に広がり透明になりすぎていない間だけ、高さと水平距離を調べる。
        if (GetTarget() && floodDamageTimer_ <= 0.0f && appear > 0.60f && fade > 0.30f &&
            std::abs(GetTarget()->GetWorldPosition().y - cell->position.y) <= kPoolVerticalTolerance &&
            PlanarDistance(GetTarget()->GetWorldPosition(), cell->position) <=
                cell->radius + GetTarget()->GetCollisionRadius()) {
            DamageTargetAt(cell->position, cell->radius + GetTarget()->GetCollisionRadius(), attack.damage,
                           {cell->direction.x * 4.0f, 3.0f, cell->direction.z * 4.0f}, attack.statusDuration,
                           attack.statusTickInterval, attack.statusTickDamage);
            floodDamageTimer_ = 0.68f;
        }

        // 寿命が終わったセルの表示と判定を一覧から除く。
        if (localAge >= cell->lifetime) {
            cell = magmaFloodCells_.erase(cell);
        } else {
            // 寿命内ならセルを残して次の要素へ進む。
            ++cell;
        }
    }
}

void EnemyMagmaSlime::UpdateChantVisual(float deltaTime) {
    // 作成済みの詠唱部品へ本体のワールド寸法と攻撃状態を渡す。未生成なら計算を省く。
    if (!chantVisual_)
        return;
    BossChantFrame frame;
    frame.casterPosition = GetWorldPosition();
    frame.groundPosition = FindGroundPoint(frame.casterPosition);
    const engine::Aabb bounds = GetModelWorldAabb();
    frame.casterRadius =
        (std::max)({(bounds.max.x - bounds.min.x) * 0.5f, (bounds.max.z - bounds.min.z) * 0.5f, baseScale_.x * 0.84f});
    frame.casterHeight = (std::max)(bounds.max.y - bounds.min.y, baseScale_.y * 1.2f);
    frame.sigilCenter =
        frame.casterPosition + lockedDirection_ * std::clamp(frame.casterRadius * 1.55f, 2.4f, 5.0f) +
        engine::Vector3{0.0f,
                currentAttack_ == AttackKind::kMagmaFlood ? frame.casterHeight * 0.35f : frame.casterHeight * 0.58f,
                0.0f};
    frame.forward = lockedDirection_;
    frame.casting = attackState_ == AttackState::kWindup;
    frame.releasing = attackState_ == AttackState::kActive;
    frame.windupProgress =
        frame.casting ? 1.0f - std::clamp(attackTimer_ / (std::max)(attackStateDuration_, 0.001f), 0.0f, 1.0f) : 1.0f;
    frame.activeElapsed = frame.releasing ? (std::max)(0.0f, attackStateDuration_ - attackTimer_) : 0.0f;
    frame.time = idleTimer_;
    frame.deltaTime = deltaTime;
    chantVisual_->Update(frame);
}
