#include "engine/graphics/3d/material/MaterialType.h"
#include <cstdint>
#include "EnemyWindSlime.h"
#include "Easing.h"
#include <numbers>

#include "BaseScene.h"
#include "game/system/combat/BulletManager.h"
#include "Character.h"
#include "CollisionConfig.h"
#include "CollisionManager.h"
#include "GpuParticleManager.h"
#include "game/system/combat/GroundEffectLocator.h"
#include "MeshEffectManager.h"
#include "SceneManager.h"
#include "game/actor/enemy/animation/SlimeBounceAnimator.h"

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace {
constexpr const char* kGustAttackId = "gust_breath";
constexpr const char* kVolleyAttackId = "aerial_wind_volley";
constexpr float kWindSlimeModelYawOffset = std::numbers::pi_v<float>;
constexpr float kGroundCollisionWorldRadius = 0.82f;
constexpr float kThrownCollisionWorldRadius = 1.18f;
constexpr float kMoveHopInterval = 0.24f;
constexpr float kMoveHopPower = 5.25f;
constexpr float kUpdraftCooldown = 1.85f;
constexpr float kSoarCooldown = 0.92f;
constexpr float kSoarLaunchSpeed = 27.0f;
constexpr float kSoarForwardSpeed = 8.0f;
constexpr float kSoarSlowFallSpeed = -6.2f;
constexpr float kSoarInvincibleDuration = 0.22f;
constexpr float kSoarSafetyDuration = 8.0f;
constexpr float kSoarEffectInterval = 0.10f;
constexpr float kUpdraftRadius = 3.8f;
constexpr float kUpdraftLiftSpeed = 18.0f;
constexpr float kBreathPushInterval = 0.13f;
constexpr float kBreathParticleInterval = 0.045f;
constexpr float kVolleyShotInterval = 0.34f;
constexpr float kVolleyFirstShotDelay = 0.52f;
constexpr float kVolleyPreferredHoverHeight = 3.10f;
constexpr float kVolleyCeilingClearance = 2.25f;
constexpr float kVolleyOrbVisualScale = 0.46f;
constexpr std::int32_t kVolleyOrbCount = 3;
constexpr float kVolleyImpactLateralSpacing = 1.05f;
constexpr float kVolleyImpactForwardSpacing = 0.38f;
constexpr const char* kIdlePreset = "enemy/wind_slime/wind_slime_idle_wisp";
constexpr const char* kChargePreset = "shared/wind_slime_charge";
constexpr const char* kBreathStreamPreset = "shared/wind_slime_breath_stream";
constexpr const char* kBreathDustPreset = "shared/wind_slime_breath_dust";
constexpr const char* kBurstPreset = "enemy/wind_slime/wind_slime_gust_burst";
constexpr const char* kImpactPreset = "shared/wind_slime_gust_impact";
constexpr const char* kOrbHoldPreset = "enemy/wind_slime/wind_slime_orb_hold";
constexpr const char* kUpdraftPreset = "shared/player_wind_updraft";
constexpr const char* kSoarTrailPreset = "shared/player_wind_dash";
constexpr const char* kBurstRingEffectPath = "Resources/json/effect/shared/effect_wind_gust_ring.json";
constexpr const char* kUpdraftSpiralEffectPath = "Resources/json/effect/shared/effect_player_wind_updraft_spiral.json";
constexpr const char* kUpdraftCounterSpiralEffectPath =
    "Resources/json/effect/shared/effect_player_wind_updraft_spiral_counter.json";
constexpr const char* kSoarLaunchEffectPath = "Resources/json/effect/shared/effect_player_wind_soar_launch.json";
constexpr const char* kSlowFallEffectPath = "Resources/json/effect/shared/effect_player_wind_slow_fall.json";
constexpr const char* kSoarLandEffectPath = "Resources/json/effect/shared/effect_player_wind_soar_land.json";



// 風弾の材質、軌跡、着弾の見た目を一つの設定として組み立てます。
BulletVisualConfig MakeWindOrbVisual(const EnemyAttackDefinition& attack) {
    // 発射後も手持ち時の材質と色を使い、軌跡と着弾は攻撃設定から選ぶ。
    BulletVisualConfig visual;
    visual.materialType = engine::MaterialType::kWindOrb;
    visual.blendMode = BlendMode::kNormal;
    visual.color = {0.42f, 1.0f, 0.80f, 0.96f};
    visual.emissive = 1.9f;
    visual.visualScale = 0.82f;
    visual.waveSpeed = 2.65f;
    visual.waveHeight = 0.72f;
    visual.waveFrequency = 12.0f;
    visual.effectType = 1.0f;
    visual.effectScale = 0.86f;
    visual.effectSoftness = 0.32f;
    visual.effectIntensity = 1.72f;
    visual.billboardScale = 1.0f;
    visual.trailPreset = attack.activeVfx;
    visual.impactPreset = attack.impactVfx;
    // 軌跡か着弾のプリセットが空の場合は、風スライムの既定設定を参照します。
    if (visual.trailPreset.empty() || visual.impactPreset.empty()) {
        // 旧設定や保存前のプレビューの空欄でも、従来の弾の見た目を保つ。
        static const auto kDefaults = EnemyAttackProfile::CreateDefault("WindSlime");
        // 既定の連射技が見つかった場合だけ、その設定から不足分を補います。
        if (const auto* volley = kDefaults.FindAttack(kVolleyAttackId)) {
            // 軌跡が空欄の場合にだけ、既定の軌跡を使います。
            if (visual.trailPreset.empty()) visual.trailPreset = volley->activeVfx;
            // 着弾が空欄の場合にだけ、既定の着弾効果を使います。
            if (visual.impactPreset.empty()) visual.impactPreset = volley->impactVfx;
        }
    }
    visual.trailInterval = 0.055f;
    visual.trailSpeedScale = 1.25f;
    return visual;
}

engine::Vector3 NormalizePlanar(engine::Vector3 value) {
    // 風の攻撃方向は水平面に固定し、対象と重なる場合は既定の前方を使う。
    value.y = 0.0f;
    const float length = std::sqrt(value.x * value.x + value.z * value.z);

    // 水平成分の長さが閾値以下なら、正規化の代わりにZ正方向を返します。
    if (length <= 0.001f) {
        return {0.0f, 0.0f, 1.0f};
    }

    return {value.x / length, 0.0f, value.z / length};
}

engine::Object3D* FindEnemyRoot(engine::Object3D* object) {
    // 子オブジェクトへの接触から被弾すべき親の敵を探す。
    for (engine::Object3D* current = object; current; current = current->GetParent()) {
        // 接触した実体自身か祖先に敵を見つけた時点で、その実体を返します。
        if (dynamic_cast<BaseEnemy*>(current)) {
            return current;
        }
    }

    return nullptr;
}
} // namespace

void EnemyWindSlime::Initialize(engine::Object3DCommon* common, const std::string& modelName) {
    // 攻撃プロフィールと地上時の球判定を本体初期化後に設定する。
    BaseEnemy::Initialize(common, modelName);
    SetName("Enemy_WindSlime");
    SetEnemyType("WindSlime");
    ReloadAttackProfile();
    SetColor({0.78f, 1.0f, 0.92f, 1.0f});
    SetDefaultColor(GetColor());
    SetCollisionAttribute(engine::collisionCategories::Get("enemy"));
    SetCollisionMask(engine::collisionCategories::Get("player") | engine::collisionCategories::Get("ground") | engine::collisionCategories::Get("player_attack") | engine::collisionCategories::Get("player_bullet"));
    SetColliderType(engine::ColliderType::kSphere);
    SyncGroundCollisionRadius();
}

void EnemyWindSlime::Update(float deltaTime) {
    // 非活動時の演出を先に整理し、通常時だけ攻撃・移動・風弾表示を進める。
    // 死亡、非表示、撃破演出、運搬または投擲後の復帰で処理済みなら、通常行動は進めません。
    if (UpdateInactiveState(deltaTime)) {
        return;
    }

    EnsureBaseScale();
    idleTimer_ += deltaTime;
    attackCooldown_ = (std::max)(0.0f, attackCooldown_ - deltaTime);
    ambientParticleTimer_ -= deltaTime;
    volleyRecoilTimer_ = (std::max)(0.0f, volleyRecoilTimer_ - deltaTime);

    // 周囲の風は攻撃とは独立した周期で出し、待機中も見せる。
    if (ambientParticleTimer_ <= 0.0f) {
        EmitDirectedWindPreset(kIdlePreset, GetWorldPosition() + engine::Vector3{0.0f, 0.72f, 0.0f}, {0.15f, 1.0f, 0.08f},
                               0.55f);
        ambientParticleTimer_ = 0.18f;
    }

    // 前フレームの縦速度は保持し、水平移動は現在の行動で決め直します。
    engine::Vector3 velocity = GetVelocity();
    velocity.x = 0.0f;
    velocity.z = 0.0f;
    UpdateWildBehavior(deltaTime, velocity);

    // 攻撃が指定した高度や速度に通常の跳ねを重ねないよう、待機中だけ接地から跳ぶ。
    if (attackState_ == AttackState::kIdle && slimeBounceAnimator::StepGroundHop(groundHopTimer_, velocity, IsGrounded(),
                                                                                deltaTime, kMoveHopInterval, 0.10f)) {
        velocity.y = (std::max)(velocity.y, kMoveHopPower);
    }

    // 行動が決めた速度と見た目を確定し、姿勢による縮尺を補正してから共通物理へ渡す。
    SetVelocity(velocity);
    ApplySlimeAnimation(deltaTime);
    SyncGroundCollisionRadius();
    BaseEnemy::Update(deltaTime);
}

bool EnemyWindSlime::HasOwnedSpecialMaterialVisuals() const {
    // 手持ち風弾が一つでも見えていれば、専用材質の描画パスを要求する。
    for (const auto& orb : heldWindOrbVisuals_) {
        // 作成済みで表示中の手持ち弾が一つでも見つかれば、特殊描画が必要です。
        if (orb && orb->GetIsVisible()) {
            return true;
        }
    }

    return false;
}

void EnemyWindSlime::DrawOwnedSpecialMaterialVisuals(uint32_t depthSrvHandle, uint32_t grabSrvHandle) {
    // 風弾の特殊材質を通常の本体描画と分け、必要な画面テクスチャを渡す。
    for (const auto& orb : heldWindOrbVisuals_) {
        // 用意済みで表示中の手持ち弾だけを特殊材質のパスへ送ります。
        if (orb && orb->GetIsVisible()) {
            orb->DrawWindOrb(depthSrvHandle, grabSrvHandle);
        }
    }
}

bool EnemyWindSlime::UpdateInactiveState(float deltaTime) {
    // 死亡または非表示になった場合、通常行動に入る前に攻撃の状態を初期化します。
    if (IsDead() || !GetIsVisible()) {
        // 非表示・死亡時は予告と手持ち弾を消し、復帰時に攻撃の途中から再開しない。
        HideAttackTelegraph();
        HideHeldWindOrbs();
        attackState_ = AttackState::kIdle;
        attackStateTimer_ = 0.0f;
        SetVelocity({0.0f, 0.0f, 0.0f});
        return true;
    }

    // 撃破中は風弾の表示を隠し、共通の撃破演出だけ進める。
    if (ShouldHandleDefeatEffect()) {
        HideAttackTelegraph();
        HideHeldWindOrbs();
        BaseEnemy::Update(deltaTime);
        return true;
    }

    // 運搬中は攻撃の予告と構えていた弾を一時的に隠す。
    if (IsCarried()) {
        HideAttackTelegraph();
        HideHeldWindOrbs();
        return true;
    }

    return UpdateThrowRecoveryState(deltaTime);
}

bool EnemyWindSlime::UpdateThrowRecoveryState(float deltaTime) {
    // 投擲中と復帰中でワールド判定半径を切り替えてから共通物理を進める。
    // 投擲の復帰期間外なら、この経路では処理せず通常行動へ返します。
    if (!IsThrowRecovering()) {
        return false;
    }

    // まだ投擲物の物理で動く間は広い衝突半径を使います。
    if (IsThrownPhysics()) {
        SyncThrownCollisionRadius();
    // 投擲中の物理が終わり、復帰だけ残る間は通常の衝突半径に戻します。
    } else {
        SyncGroundCollisionRadius();
    }

    BaseEnemy::Update(deltaTime);
    return true;
}

void EnemyWindSlime::EnsureBaseScale() {
    // 攻撃の変形が始まる前の配置スケールを一度だけ記録する。
    if (!hasBaseScale_) {
        baseScale_ = GetScale();
        hasBaseScale_ = true;
    }
}

void EnemyWindSlime::UpdateWildBehavior(float deltaTime, engine::Vector3& velocity) {
    // 攻撃中に対象が外れた場合でも、直前に確定した向きと距離を使って更新を続ける。
    engine::Vector3 direction = lockedAttackDirection_;
    float distance = lockedTargetDistance_;

    // 追跡対象と自身の行動パラメーターがある場合にだけ、現在の水平距離と方向を測り直します。
    if (GetTarget() && GetParameters().has_value()) {
        const engine::Vector3 toTarget = GetTarget()->GetWorldPosition() - GetWorldPosition();
        direction = NormalizePlanar(toTarget);
        distance = std::sqrt(toTarget.x * toTarget.x + toTarget.z * toTarget.z);
    }

    // 攻撃フェーズが進行中なら、索敵と移動の代わりに攻撃の更新を呼びます。
    if (attackState_ != AttackState::kIdle) {
        // 攻撃中は通常の追跡移動を止め、攻撃フェーズごとに向きと予告を制御する。
        UpdateAttackState(deltaTime, velocity, direction, distance);
        return;
    }

    UpdateIdleBehavior(deltaTime, velocity, direction, distance);
}

void EnemyWindSlime::UpdateIdleBehavior(float deltaTime, engine::Vector3& velocity, const engine::Vector3& direction, float distance) {
    // 待機中に索敵と距離調整を行い、射程に合う攻撃を選ぶ。
    // 対象かパラメーターが無い場合は追跡せず、徘徊速度とその方向を適用します。
    if (!GetTarget() || !GetParameters().has_value()) {
        const float speed = GetParameters().has_value() ? (std::max)(0.55f, GetParameters()->speed * 0.45f) : 0.8f;
        velocity = CalculateWanderVelocity(deltaTime, speed, 0.72f);
        UpdateFacing(velocity);
        return;
    }

    // 発見リアクションが続く間は水平移動をせず、対象の方を向きます。
    if (UpdateNoticeReaction(deltaTime, distance, GetDetectionRange(), direction)) {
        velocity.x = 0.0f;
        velocity.z = 0.0f;
        UpdateFacing(direction);
        return;
    }

    // プレビューでは指定技だけを許し、実戦では近距離ブレスから射程を順に比較する。
    const EnemyAttackDefinition& gust = GetAttackDefinition(kGustAttackId);
    const EnemyAttackDefinition& volley = GetAttackDefinition(kVolleyAttackId);
    const bool allowGust = debugPreviewAttackId_.empty() || debugPreviewAttackId_ == kGustAttackId;
    const bool allowVolley = debugPreviewAttackId_.empty() || debugPreviewAttackId_ == kVolleyAttackId;
    UpdateFacing(direction);

    // ブレスが許可され、射程内で再使用待ちが無ければ近距離攻撃を優先します。
    if (allowGust && distance >= gust.minRange && distance <= gust.maxRange && attackCooldown_ <= 0.0f) {
        StartGustBreath(direction);
    // ブレスを開始せず、連射が許可され射程と再使用条件を満たすなら三連風弾を選びます。
    } else if (allowVolley && distance >= volley.minRange && distance <= volley.maxRange && attackCooldown_ <= 0.0f) {
        StartAerialWindVolley(direction, distance);
    // 攻撃できなくても索敵範囲内なら、ブレスの間合いに向けて前後に移動します。
    } else if (distance <= GetDetectionRange()) {
        // 近付き過ぎた場合は後退し、息攻撃に適した距離を取り直す。
        const float speed = (std::max)(0.0f, GetParameters()->speed) * 1.12f;
        const float approach = distance > gust.maxRange * 0.78f ? 1.0f : -0.46f;
        velocity.x = direction.x * speed * approach;
        velocity.z = direction.z * speed * approach;
    // 索敵範囲の外にいる場合は、目標への追跡をやめて徘徊します。
    } else {
        velocity = CalculateWanderVelocity(deltaTime, (std::max)(0.55f, GetParameters()->speed * 0.48f), 0.72f);
        UpdateFacing(velocity);
    }
}

void EnemyWindSlime::UpdateAttackState(float deltaTime, engine::Vector3& velocity, const engine::Vector3& direction, float distance) {
    // 攻撃を進める間は、通常の歩行を加えずそのフレームの段階だけを処理する。
    velocity.x = 0.0f;
    velocity.z = 0.0f;

    switch (attackState_) {
    case AttackState::kGustWindup:
        UpdateGustWindup(deltaTime, direction, distance);
        break;
    case AttackState::kGustActive:
        UpdateGustActive(deltaTime, distance);
        break;
    case AttackState::kVolleyTakeoff:
        UpdateVolleyTakeoff(deltaTime, velocity, direction, distance);
        break;
    case AttackState::kVolleyActive:
        UpdateVolleyActive(deltaTime, velocity, direction, distance);
        break;
    case AttackState::kVolleyLanding:
        UpdateVolleyLanding(deltaTime, velocity);
        break;
    case AttackState::kRecover:
        UpdateAttackRecovery(deltaTime);
        break;
    case AttackState::kIdle:
        // 待機中の索敵と技の選択は UpdateIdleBehavior() が担当する。
        break;
    }
}

void EnemyWindSlime::UpdateGustWindup(float deltaTime, const engine::Vector3& direction, float distance) {
    // ブレスの予備動作の前半だけ方向を追い、予告後は狙いを固定する。
    const EnemyAttackDefinition& attack = GetAttackDefinition(kGustAttackId);
    const float duration = (std::max)(0.01f, attack.windupDuration);
    attackStateTimer_ = (std::max)(0.0f, attackStateTimer_ - deltaTime);
    breathParticleTimer_ -= deltaTime;
    const float progress = std::clamp(1.0f - attackStateTimer_ / duration, 0.0f, 1.0f);

    // 溜めの進行率が58%に達する前だけ、対象方向と距離を更新します。
    if (progress < 0.58f) {
        lockedAttackDirection_ = direction;
        lockedTargetDistance_ = distance;
        UpdateFacing(direction);
    }

    ShowAttackTelegraphCone(GetWorldPosition(), lockedAttackDirection_, attack.maxRange, 0.72f, attack.radius * 2.0f,
                            progress, {0.42f, 1.0f, 0.86f, 0.82f});
    // 吹き出す前に予告を一度だけ強調する。
    if (!warningTriggered_ && attackStateTimer_ <= attack.warningLeadTime) {
        TriggerAttackTelegraphCue({0.70f, 1.0f, 0.94f, 1.0f});
        warningTriggered_ = true;
    }

    // 溜め用の粒子を出す周期に達したら、進行度に応じた速度で本体の方へ風を出します。
    if (breathParticleTimer_ <= 0.0f) {
        EmitDirectedWindPreset(kChargePreset, GetWorldPosition() + engine::Vector3{0.0f, 0.72f, 0.0f},
                               lockedAttackDirection_ * -1.0f + engine::Vector3{0.0f, 0.18f, 0.0f}, 0.82f + progress * 0.75f);
        breathParticleTimer_ += 0.07f;
    }

    // 溜めが終わったら吹き出しを開始し、次の更新ですぐ風と外力を出せるよう時計をゼロにする。
    if (attackStateTimer_ <= 0.0f) {
        attackState_ = AttackState::kGustActive;
        attackStateTimer_ = (std::max)(0.18f, attack.activeDuration);
        breathParticleTimer_ = 0.0f;
        breathPushTimer_ = 0.0f;
        breathParticleCursor_ = 0;
        EmitWindPreset(kBurstPreset, GetWorldPosition() + engine::Vector3{0.0f, 0.72f, 0.0f});
    }
}

void EnemyWindSlime::UpdateGustActive(float deltaTime, float distance) {
    // ブレスが持続する間、固定方向への押し出しと風粒子をそれぞれの周期で発生させる。
    const EnemyAttackDefinition& attack = GetAttackDefinition(kGustAttackId);
    attackStateTimer_ = (std::max)(0.0f, attackStateTimer_ - deltaTime);
    breathParticleTimer_ -= deltaTime;
    breathPushTimer_ -= deltaTime;
    const engine::Vector3 origin = GetWorldPosition() + engine::Vector3{0.0f, 0.72f, 0.0f};
    const float pushProgress =
        breathPushTimer_ <= 0.0f ? 1.0f : 1.0f - std::clamp(breathPushTimer_ / kBreathPushInterval, 0.0f, 1.0f);

    ShowAttackTelegraphCone(GetWorldPosition(), lockedAttackDirection_, attack.maxRange, 0.72f,
                            attack.radius * 2.0f, pushProgress, {0.46f, 1.0f, 0.84f, 0.72f});
    // 見た目の風は外力より短い間隔で足し、切れ目なく見せる。
    if (breathParticleTimer_ <= 0.0f) {
        EmitWindBreathParticles(origin, lockedAttackDirection_, attack.maxRange);
        breathParticleTimer_ += kBreathParticleInterval;
    }

    // 予告円錐の進みと同じ周期で外力を与え、一続きのブレスでも毎フレーム押さない。
    if (breathPushTimer_ <= 0.0f) {
        DispatchEnemyBreathPush(lockedAttackDirection_, distance);
        breathPushTimer_ += kBreathPushInterval;
    }

    // 持続時間を使い切ったら予告を消し、硬直へ進む。
    if (attackStateTimer_ <= 0.0f) {
        BeginRecover(attack);
    }
}

void EnemyWindSlime::UpdateVolleyTakeoff(float deltaTime, engine::Vector3& velocity, const engine::Vector3& direction, float distance) {
    // 風弾の準備中に上昇と着弾予告を進め、上昇を終えたら発射段階へ移る。
    const EnemyAttackDefinition& attack = GetAttackDefinition(kVolleyAttackId);
    const float duration = (std::max)(0.01f, attack.windupDuration);
    attackStateTimer_ = (std::max)(0.0f, attackStateTimer_ - deltaTime);
    breathParticleTimer_ -= deltaTime;
    const float progress = std::clamp(1.0f - attackStateTimer_ / duration, 0.0f, 1.0f);

    // 離陸準備の64%までは対象の位置を追い、三つの着弾地点を更新します。
    if (progress < 0.64f) {
        // 離陸前半だけ追尾し、後半は着弾予告の中心を固定する。
        lockedAttackDirection_ = direction;
        lockedTargetDistance_ = distance;
        UpdateVolleyImpactCenters();
    }

    UpdateFacing(lockedAttackDirection_);
    // 地面から滞空位置までの高度を滑らかに補間し、地上の予兆と手元の弾を同じ進行率で更新する。
    const float height = volleyGroundY_ + (volleyHoverY_ - volleyGroundY_) * Easing::SmoothStep01(progress);
    HoldVolleyAltitude(height, deltaTime, velocity);
    ShowVolleyImpactTelegraphs(progress);
    UpdateHeldWindOrbs(deltaTime, Easing::SmoothStep01((progress - 0.38f) / 0.52f));

    // 地上の上昇風と本体の溜め粒子を同時に出し、離陸開始位置が分かるようにする。
    if (breathParticleTimer_ <= 0.0f) {
        const engine::Vector3 liftOrigin = {GetWorldPosition().x, volleyGroundY_ + 0.12f, GetWorldPosition().z};
        EmitDirectedWindPreset(kUpdraftPreset, liftOrigin,
                               {-lockedAttackDirection_.x * 0.12f, 1.0f, -lockedAttackDirection_.z * 0.12f},
                               1.0f + progress * 0.72f);
        EmitDirectedWindPreset(kChargePreset, GetWorldPosition() + engine::Vector3{0.0f, 0.72f, 0.0f}, {0.0f, 1.0f, 0.0f},
                               0.88f + progress * 0.64f);
        breathParticleTimer_ += 0.065f;
    }

    // 実行へ移る少し前に一度だけ予兆を強調し、上昇中に毎フレーム通知を出さない。
    if (!warningTriggered_ && attackStateTimer_ <= attack.warningLeadTime) {
        TriggerAttackTelegraphCue({0.72f, 1.0f, 0.92f, 1.0f});
        warningTriggered_ = true;
    }

    // 上昇完了後に弾の保持演出を発射段階へ移す。
    if (attackStateTimer_ <= 0.0f) {
        attackState_ = AttackState::kVolleyActive;
        // 設定の発動時間が短くても、全弾の発射間隔と最後の余韻に必要な時間を確保する。
        const float minimumActive = kVolleyFirstShotDelay + kVolleyShotInterval * 2.0f + 0.28f;
        attackStateTimer_ = (std::max)(minimumActive, attack.activeDuration);
        volleyShotTimer_ = kVolleyFirstShotDelay;
        volleyShotCount_ = 0;
        volleyVisualTimer_ = 0.0f;
        EmitWindPreset(kBurstPreset, GetWorldPosition() + engine::Vector3{0.0f, 0.82f, 0.0f});
    }
}

void EnemyWindSlime::UpdateVolleyActive(float deltaTime, engine::Vector3& velocity, const engine::Vector3& direction, float distance) {
    // 浮遊高度を保ちながら三発の風弾を順に放ち、全弾と発動時間を消化してから下降する。
    const EnemyAttackDefinition& attack = GetAttackDefinition(kVolleyAttackId);
    attackStateTimer_ = (std::max)(0.0f, attackStateTimer_ - deltaTime);
    volleyShotTimer_ -= deltaTime;
    // 実行中は浮遊高度を保ちつつ向きを対象へ合わせる。着弾予兆の中心を決める離陸中の処理とは別。
    const float hoverBob = std::sin(idleTimer_ * 5.8f) * 0.10f;
    HoldVolleyAltitude(volleyHoverY_ + hoverBob, deltaTime, velocity);
    UpdateFacing(direction);
    lockedAttackDirection_ = direction;
    lockedTargetDistance_ = distance;

    // 最初の発射待ちと連射間隔を分け、未発射の弾に対応する予兆を残す。
    if (volleyShotCount_ < kVolleyOrbCount) {
        const float shotInterval = volleyShotCount_ == 0 ? (std::max)(kVolleyFirstShotDelay, 0.01f)
                                                         : (std::max)(kVolleyShotInterval, 0.01f);
        const float shotProgress = 1.0f - std::clamp(volleyShotTimer_ / shotInterval, 0.0f, 1.0f);
        ShowVolleyImpactTelegraphs(shotProgress);
    // 三発が発射済みなら、地上に残っている着弾予告を隠します。
    } else {
        HideAttackTelegraph();
    }

    UpdateHeldWindOrbs(deltaTime);

    // 大きなdeltaTimeで発射時刻を跨いでも、必要な弾数を順に処理する。
    while (volleyShotCount_ < kVolleyOrbCount && volleyShotTimer_ <= 0.0f) {
        FireAerialWindOrb(volleyShotCount_);
        ++volleyShotCount_;
        volleyRecoilTimer_ = 0.18f;
        volleyShotTimer_ += kVolleyShotInterval;
    }

    // 時間だけで着地せず、予定したすべての弾を発射してから下降へ移る。
    if (attackStateTimer_ <= 0.0f && volleyShotCount_ >= kVolleyOrbCount) {
        BeginVolleyLanding(attack);
    }
}

void EnemyWindSlime::UpdateVolleyLanding(float deltaTime, engine::Vector3& velocity) {
    // 着地高度まで下がり、接地を確定してから硬直に入る。
    const EnemyAttackDefinition& attack = GetAttackDefinition(kVolleyAttackId);
    const float duration = (std::max)(0.16f, attack.recoveryDuration);
    attackStateTimer_ = (std::max)(0.0f, attackStateTimer_ - deltaTime);
    const float progress = std::clamp(1.0f - attackStateTimer_ / duration, 0.0f, 1.0f);
    // 下降を始めた高さから地面へ補間し、連射が終わったので保持弾を隠す。
    const float height = volleyLandingStartY_ + (volleyGroundY_ - volleyLandingStartY_) * Easing::SmoothStep01(progress);
    HoldVolleyAltitude(height, deltaTime, velocity);
    HideHeldWindOrbs();
    breathParticleTimer_ -= deltaTime;

    // 下降中に粒子の周期を迎えたら、足元から下向きの風を出します。
    if (breathParticleTimer_ <= 0.0f) {
        EmitDirectedWindPreset(kUpdraftPreset, GetWorldPosition(), {0.0f, -1.0f, 0.0f}, 0.78f);
        breathParticleTimer_ += 0.09f;
    }

    // 下降タイマーが満了したら、接地位置を確定して硬直へ移ります。
    if (attackStateTimer_ <= 0.0f) {
        // 下降が完了したら地面へ座標を固定し、衝撃を出して短い硬直へ移る。
        engine::Vector3 position = GetTranslate();
        position.y = volleyGroundY_;
        SetTranslate(position);
        velocity.y = 0.0f;
        SetGrounded(true);
        EmitWindPreset(kImpactPreset, position + engine::Vector3{0.0f, 0.16f, 0.0f});
        attackState_ = AttackState::kRecover;
        recoveryDuration_ = 0.18f;
        attackStateTimer_ = recoveryDuration_;
    }
}

void EnemyWindSlime::UpdateAttackRecovery(float deltaTime) {
    // 予告を消して硬直を進め、満了したら待機に戻る。
    HideAttackTelegraph();
    attackStateTimer_ = (std::max)(0.0f, attackStateTimer_ - deltaTime);

    // 硬直タイマーがゼロになった時点で、次の更新から待機行動に戻れるようにします。
    if (attackStateTimer_ <= 0.0f) {
        attackState_ = AttackState::kIdle;
    }
}

void EnemyWindSlime::StartGustBreath(const engine::Vector3& direction) {
    // ブレスの方向を記録し、予告を出す時間を攻撃プロフィールから取得する。
    const EnemyAttackDefinition& attack = GetAttackDefinition(kGustAttackId);
    attackState_ = AttackState::kGustWindup;
    attackStateTimer_ = (std::max)(0.01f, attack.windupDuration);
    lockedAttackDirection_ = NormalizePlanar(direction);
    warningTriggered_ = false;
    breathParticleTimer_ = 0.0f;
}

void EnemyWindSlime::StartAerialWindVolley(const engine::Vector3& direction, float distance) {
    // 離陸前の地面高さと着弾方向を保存し、三連風弾の予告を準備する。
    const EnemyAttackDefinition& attack = GetAttackDefinition(kVolleyAttackId);
    attackState_ = AttackState::kVolleyTakeoff;
    attackStateTimer_ = (std::max)(0.01f, attack.windupDuration);
    lockedAttackDirection_ = NormalizePlanar(direction);
    lockedTargetDistance_ = distance;
    volleyGroundY_ = GetTranslate().y;
    volleyHoverY_ = ResolveVolleyHoverY();
    volleyLandingStartY_ = volleyHoverY_;
    volleyShotTimer_ = 0.0f;
    volleyVisualTimer_ = 0.0f;
    volleyRecoilTimer_ = 0.0f;
    volleyShotCount_ = 0;
    warningTriggered_ = false;
    breathParticleTimer_ = 0.0f;
    UpdateVolleyImpactCenters();
    SetGrounded(false);
    EnsureHeldWindOrbs();
    HideHeldWindOrbs();
}

void EnemyWindSlime::BeginRecover(const EnemyAttackDefinition& attack) {
    // 攻撃表示を終え、プロフィールの硬直と再使用待ちへ移る。
    attackState_ = AttackState::kRecover;
    recoveryDuration_ = (std::max)(0.05f, attack.recoveryDuration);
    attackStateTimer_ = recoveryDuration_;
    attackCooldown_ = attack.cooldown;
    HideAttackTelegraph();
}

void EnemyWindSlime::BeginVolleyLanding(const EnemyAttackDefinition& attack) {
    // 最後の弾を放した後に予告と手持ち弾を消し、現在高度から降下する。
    attackState_ = AttackState::kVolleyLanding;
    attackStateTimer_ = (std::max)(0.16f, attack.recoveryDuration);
    recoveryDuration_ = attackStateTimer_;
    attackCooldown_ = attack.cooldown;
    volleyLandingStartY_ = GetTranslate().y;
    volleyVisualTimer_ = 0.0f;
    breathParticleTimer_ = 0.0f;
    HideAttackTelegraph();
    HideHeldWindOrbs();
}

void EnemyWindSlime::FireAerialWindOrb(std::int32_t orbIndex) {
    const EnemyAttackDefinition& attack = GetAttackDefinition(kVolleyAttackId);
    // 見た目の弾が浮かんでいた座標から実弾を放つ。
    const engine::Vector3 spawnPosition = ComputeHeldWindOrbPosition(orbIndex);
    engine::Vector3 aim = lockedAttackDirection_ + engine::Vector3{0.0f, -0.08f, 0.0f};
    float targetDistance = lockedTargetDistance_;

    // 弾番号が予告配列の範囲内なら、その着弾点を使って発射方向と距離を決めます。
    if (orbIndex >= 0 && orbIndex < static_cast<std::int32_t>(volleyImpactCenters_.size())) {
        // 地上の予告円と実際の弾着点を一致させます。
        aim = volleyImpactCenters_[orbIndex] + engine::Vector3{0.0f, 0.24f, 0.0f} - spawnPosition;
        targetDistance = engine::Math::Length(aim);
    }

    // 発射位置と着弾点が近すぎる場合は、固定していた攻撃方向を少し下に向けます。
    if (engine::Math::Length(aim) <= 0.001f) {
        aim = {lockedAttackDirection_.x, -0.08f, lockedAttackDirection_.z};
    }

    aim = engine::Math::Normalize(aim);

    // 着弾点までの距離に応じて速度を決め、攻撃設定の上下限に収める。
    const float minimumSpeed = attack.minSpeed > 0.0f ? attack.minSpeed : 14.0f;
    const float maximumSpeed = attack.maxSpeed > minimumSpeed ? attack.maxSpeed : 22.0f;
    const float speed = std::clamp(targetDistance * 1.65f, minimumSpeed, maximumSpeed);
    const float lifetime = attack.lifetime > 0.0f ? attack.lifetime : 2.8f;
    const float radius = (std::max)(0.32f, attack.radius);
    BulletManager::GetInstance()->Fire(spawnPosition, aim * speed, engine::collisionCategories::Get("enemy_attack"), engine::collisionCategories::Get("player") | engine::collisionCategories::Get("ground"),
                                       "Primitives/sphere", radius, lifetime, MakeWindOrbVisual(attack), attack.damage, {},
                                       DamageType::kPhysical);

    // 弾への切り替えと同時に発射口へ風を出し、発射済みの手持ち表示を消す。
    EmitDirectedWindPreset(kBurstPreset, spawnPosition, aim, 1.12f);

    // 発射した番号に対応する表示用の弾がある場合だけ、その弾を隠します。
    if (orbIndex >= 0 && orbIndex < static_cast<std::int32_t>(heldWindOrbVisuals_.size()) && heldWindOrbVisuals_[orbIndex]) {
        heldWindOrbVisuals_[orbIndex]->SetIsVisible(false);
    }
}

void EnemyWindSlime::UpdateVolleyImpactCenters() {
    // 対象の水平移動を上限付きで先読みし、三つの着弾点を左右に分散する。
    const EnemyAttackDefinition& attack = GetAttackDefinition(kVolleyAttackId);
    const engine::Vector3 forward = NormalizePlanar(lockedAttackDirection_);
    const engine::Vector3 right = {forward.z, 0.0f, -forward.x};

    engine::Vector3 targetPosition =
        GetWorldPosition() + forward * std::clamp(lockedTargetDistance_, attack.minRange, attack.maxRange);
    engine::Vector3 targetVelocity = {};

    // 追跡対象が Character なら、現在座標と水平速度を先読みの基準に使います。
    if (const Character* targetCharacter = dynamic_cast<const Character*>(GetTarget())) {
        targetPosition = targetCharacter->GetWorldPosition();
        targetVelocity = targetCharacter->GetVelocity();
        targetVelocity.y = 0.0f;

        const float speed = engine::Math::Length(targetVelocity);
        constexpr float kMaximumPredictionSpeed = 6.0f;

        // 走行が速い対象でも予告が遠くへ飛ばないよう、速度の大きさが6を超えるときに制限します。
        if (speed > kMaximumPredictionSpeed && speed > 0.001f) {
            targetVelocity = targetVelocity * (kMaximumPredictionSpeed / speed);
        }
    }

    for (std::int32_t index = 0; index < kVolleyOrbCount; ++index) {
        const float centeredIndex = static_cast<float>(index - 1);
        const float leadTime = kVolleyFirstShotDelay + kVolleyShotInterval * static_cast<float>(index);
        engine::Vector3 impact = targetPosition + targetVelocity * (leadTime * 0.42f);
        impact += right * (centeredIndex * kVolleyImpactLateralSpacing);
        impact += forward * (-centeredIndex * kVolleyImpactForwardSpacing);
        volleyImpactCenters_[index] = GroundEffectLocator::ResolveGroundPosition(impact);
    }
}

void EnemyWindSlime::ShowVolleyImpactTelegraphs(float progress) {
    // 発射済みの弾の予告は消し、残りの着弾点だけ表示する。
    if (volleyShotCount_ >= kVolleyOrbCount) {
        HideAttackTelegraph();
        return;
    }

    const EnemyAttackDefinition& attack = GetAttackDefinition(kVolleyAttackId);
    const std::size_t firstIndex = static_cast<std::size_t>((std::max)(0, volleyShotCount_));
    ShowAttackTelegraphImpactAreas(volleyImpactCenters_.data() + firstIndex, volleyImpactCenters_.size() - firstIndex,
                                   attack.radius * 1.48f, progress, {0.48f, 1.0f, 0.82f, 0.80f});
}

float EnemyWindSlime::ResolveVolleyHoverY() {
    // 頭上を球で調べ、天井と重ならない高さまで浮遊目標を下げる。
    constexpr float kProbeHeight = 0.92f;
    const engine::Vector3 origin = GetWorldPosition() + engine::Vector3{0.0f, kProbeHeight, 0.0f};
    engine::PhysicsQueryFilter filter;
    filter.mask = engine::collisionCategories::Get("ground");
    filter.ignoredObject = this;
    filter.ignoreDescendants = true;
    filter.includeTriggers = false;
    const engine::RaycastHit hit = engine::CollisionManager::GetInstance()->SphereCast(
        origin, 0.46f, {0.0f, 1.0f, 0.0f}, kVolleyPreferredHoverHeight + kVolleyCeilingClearance, filter);

    float hoverHeight = kVolleyPreferredHoverHeight;

    // 頭上の球キャストが地形に当たった場合は、天井までの距離から安全な浮遊目標を求めます。
    if (hit.isHit) {
        const float availableHeight = kProbeHeight + hit.distance - kVolleyCeilingClearance;
        hoverHeight = (std::min)(hoverHeight, (std::max)(0.42f, availableHeight));
    }

    return GetTranslate().y + hoverHeight;
}

void EnemyWindSlime::HoldVolleyAltitude(float height, float deltaTime, engine::Vector3& velocity) {
    // 滞空フェーズでは高さを演出側が決め、地上接触扱いを解除する。
    engine::Vector3 position = GetTranslate();
    position.y = height;
    SetTranslate(position);
    velocity.y = GetParameters().has_value() ? GetParameters()->gravity * deltaTime : 0.0f;
    SetGrounded(false);
}

void EnemyWindSlime::EnsureHeldWindOrbs() {
    // 発射前の三つの風弾は表示専用とし、接触判定を持つ実弾は発射時に作る。
    // 描画の共通設定を取得できなければ、風弾のダミーは生成しません。
    if (!GetObjectCommon()) {
        return;
    }

    for (std::int32_t index = 0; index < static_cast<std::int32_t>(heldWindOrbVisuals_.size()); ++index) {
        // 作成済みのスロットは使い回すため、空いているものだけ初期化します。
        if (heldWindOrbVisuals_[index]) {
            continue;
        }

        auto orb = std::make_unique<engine::Object3D>();
        orb->Initialize(GetObjectCommon());
        orb->SetName("WindSlime_HeldOrb_" + std::to_string(index));
        orb->SetModel("Primitives/sphere");
        orb->SetCollisionAttribute(0);
        orb->SetCollisionMask(0);
        orb->SetMaterialType(engine::MaterialType::kWindOrb);
        orb->SetBlendMode(BlendMode::kNormal);
        orb->SetColor({0.46f, 1.0f, 0.82f, 0.94f});
        orb->SetEmissive(1.8f);
        orb->SetMetallic(0.0f);
        orb->SetRoughness(0.24f);

        // 描画実体を取得できる場合は、特殊材質用の領域を調べます。
        if (engine::MeshRenderer* renderer = orb->GetMeshRenderer()) {
            // 領域がある場合は、波の設定と弾番号に応じた効果タイプを設定します。
            if (auto* param = renderer->GetWaterParamData()) {
                param->waveSpeed = 2.35f;
                param->waveHeight = 0.62f;
                param->waveFrequency = 11.0f;
                param->effectType = static_cast<float>(index) * 0.5f;
                param->effectScale = 0.88f;
                param->effectSoftness = 0.36f;
                param->effectIntensity = 1.58f;
            }
        }

        orb->SetScale({kVolleyOrbVisualScale, kVolleyOrbVisualScale, kVolleyOrbVisualScale});
        orb->SetIsVisible(false);
        heldWindOrbVisuals_[index] = std::move(orb);
    }
}

void EnemyWindSlime::UpdateHeldWindOrbs(float deltaTime, float appearProgress) {
    // 弾を順に可視化し、発射済みの位置は隠して残数を見た目へ反映する。
    EnsureHeldWindOrbs();
    volleyVisualTimer_ -= deltaTime;

    for (std::int32_t index = 0; index < static_cast<std::int32_t>(heldWindOrbVisuals_.size()); ++index) {
        engine::Object3D* orb = heldWindOrbVisuals_[index].get();

        // 表示用の弾が作られていないスロットは、更新を飛ばします。
        if (!orb) {
            continue;
        }

        const float appearThreshold = static_cast<float>(index) / static_cast<float>(kVolleyOrbCount);
        const bool isReady = appearProgress >= appearThreshold && index >= volleyShotCount_;
        orb->SetIsVisible(isReady);

        // 出現順に達していない弾と発射済みの弾は、非表示にして姿勢の更新も省きます。
        if (!isReady) {
            continue;
        }

        const float localAppear =
            Easing::SmoothStep01((appearProgress - appearThreshold) * static_cast<float>(kVolleyOrbCount));
        const float pulse = 1.0f + std::sin(idleTimer_ * 9.0f + static_cast<float>(index) * 1.8f) * 0.07f;
        const float scale = kVolleyOrbVisualScale * (0.32f + localAppear * 0.68f) * pulse;
        const engine::Vector3 position = ComputeHeldWindOrbPosition(index);
        orb->SetTranslate(position);
        orb->SetScale({scale, scale, scale});
        orb->SetRotation({idleTimer_ * 1.8f, idleTimer_ * 2.7f + static_cast<float>(index), idleTimer_ * 1.2f});
        orb->Update(deltaTime);

        // 粒子更新の周期に達したフレームでは、準備できた弾すべてから風を出します。
        if (volleyVisualTimer_ <= 0.0f) {
            const engine::Vector3 tangent =
                NormalizePlanar(lockedAttackDirection_ + engine::Vector3{static_cast<float>(index - 1) * 0.28f, 0.22f,
                                                                 static_cast<float>(1 - index) * 0.18f});
            EmitDirectedWindPreset(kOrbHoldPreset, position, tangent, 0.88f + static_cast<float>(index) * 0.08f);
        }
    }

    // 全スロットの処理後に共通タイマーを戻し、次の粒子発生まで間を空けます。
    if (volleyVisualTimer_ <= 0.0f) {
        volleyVisualTimer_ = 0.075f;
    }
}

void EnemyWindSlime::HideHeldWindOrbs() {
    // 攻撃中断・着地時に表示用の弾だけを隠す。
    for (auto& orb : heldWindOrbVisuals_) {
        // 作成済みの表示用の弾だけを対象にし、実弾は操作しません。
        if (orb) {
            orb->SetIsVisible(false);
        }
    }
}

engine::Vector3 EnemyWindSlime::ComputeHeldWindOrbPosition(std::int32_t orbIndex) const {
    // 三つの風弾を進行方向に対して左右へ並べ、中央だけ少し高く置く。
    const engine::Vector3 direction = NormalizePlanar(lockedAttackDirection_);
    const engine::Vector3 right = {direction.z, 0.0f, -direction.x};
    const float sideOffset = static_cast<float>(orbIndex - 1) * 0.92f;
    const float centerLift = orbIndex == 1 ? 0.18f : 0.0f;
    const float bob = std::sin(idleTimer_ * 5.8f + static_cast<float>(orbIndex) * 1.9f) * 0.10f;
    return GetWorldPosition() + right * sideOffset + direction * 0.18f + engine::Vector3{0.0f, 1.82f + centerLift + bob, 0.0f};
}

void EnemyWindSlime::DispatchEnemyBreathPush(const engine::Vector3& direction, float distance) {
    // 射程だけでなく向きも確認し、近距離ほど強い外力を標的へ与える。
    const EnemyAttackDefinition& attack = GetAttackDefinition(kGustAttackId);
    Character* character = dynamic_cast<Character*>(GetTarget());

    // 外力を受けるキャラクターがいないか、余裕を含めた距離の上限を超えるときは押しません。
    if (!character || distance > attack.maxRange + 0.75f) {
        return;
    }

    const engine::Vector3 toTarget = GetTarget()->GetWorldPosition() - GetWorldPosition();
    const engine::Vector3 targetDirection = NormalizePlanar(toTarget);
    const float facingDot = engine::Math::Dot(direction, targetDirection);

    // 攻撃の正面と対象方向の内積が0.24未満なら、ブレスの角度外として外力を与えません。
    if (facingDot < 0.24f) {
        return;
    }

    const float falloff = 1.0f - std::clamp(distance / (attack.maxRange + 0.75f), 0.0f, 1.0f);
    const float planarForce = 22.0f + falloff * 8.0f;
    character->ApplyExternalImpulse({direction.x * planarForce, 6.0f + falloff * 2.5f, direction.z * planarForce},
                                    0.24f);
    EmitDirectedWindPreset(kImpactPreset, GetTarget()->GetWorldPosition() + engine::Vector3{0.0f, 0.72f, 0.0f}, direction, 1.15f);
}

void EnemyWindSlime::BeginThrown(const engine::Vector3& initialVelocity) {
    // 風攻撃を止めて予告と手持ち弾を消し、投擲時の判定半径へ切り替える。
    EnsureBaseScale();
    attackState_ = AttackState::kIdle;
    attackStateTimer_ = 0.0f;
    warningTriggered_ = false;
    HideAttackTelegraph();
    HideHeldWindOrbs();
    SetScale(baseScale_);
    SyncThrownCollisionRadius();
    BaseEnemy::BeginThrown(initialVelocity);
}

std::unique_ptr<engine::Object3D> EnemyWindSlime::Clone() const {
    // 複製先を初期化してから配置設定と対象を引き継ぐ。
    auto clone = std::make_unique<EnemyWindSlime>();
    clone->Initialize(GetObjectCommon(), GetModelName());
    clone->CopyFrom(this);
    clone->SetTarget(GetTarget());
    clone->SetDetectionRange(GetDetectionRange());
    return clone;
}

void EnemyWindSlime::SetDebugPreviewAttackId(const std::string& attackId) {
    // プレビュー対象の変更時は前の攻撃を破棄し、選択した技をすぐ確認できるようにする。
    debugPreviewAttackId_ = attackId;
    attackCooldown_ = 0.0f;
    attackState_ = AttackState::kIdle;
    attackStateTimer_ = 0.0f;
    volleyShotCount_ = 0;
    HideHeldWindOrbs();
}

const char* EnemyWindSlime::GetDebugAttackPhaseName() const {
    // 実行中の段階をプレビューのタイムラインに表示する名前へ変換する。
    switch (attackState_) {
    case AttackState::kGustWindup:
        return "暴風ブレス・溜め";

    case AttackState::kGustActive:
        return "暴風ブレス・吹き飛ばし中";

    case AttackState::kVolleyTakeoff:
        return "三連風弾・風で上昇";

    case AttackState::kVolleyActive:
        return volleyShotCount_ == 0 ? "三連風弾・頭上に形成" : "三連風弾・順番に投射";

    case AttackState::kVolleyLanding:
        return "三連風弾・着地";

    case AttackState::kRecover:
        return "攻撃後・反動";

    default:
        return attackCooldown_ > 0.0f ? "再使用待ち" : "待機・移動";
    }
}

void EnemyWindSlime::ApplyManagedScale(const engine::Vector3& scale) {
    // エディターの大きさ変更を攻撃中の変形基準にも反映する。
    baseScale_ = scale;
    hasBaseScale_ = true;
    SetScale(scale);
}

void EnemyWindSlime::UpdateFacing(const engine::Vector3& direction) {
    // モデルの正面補正を加え、標的方向へ最短角で振り向く。
    // 水平移動の向きがほぼゼロの場合は、向きの補間を進めません。
    if (direction.x * direction.x + direction.z * direction.z <= 0.0001f) {
        return;
    }

    const float targetYaw = std::atan2(direction.x, direction.z) + kWindSlimeModelYawOffset;
    SetRotationY(engine::Math::LerpShortAngle(GetRotation().y, targetYaw, 0.18f));
}

void EnemyWindSlime::ApplySlimeAnimation(float deltaTime) {
    // ブレス・浮遊・発射反動・着地の姿勢を状態別に作り、通常の跳ね姿勢へ補間する。
    engine::Vector3 targetScale = baseScale_;
    engine::Vector3 targetRotation = {0.0f, GetRotation().y, 0.0f};

    // ブレスの溜めでは押しつぶした姿勢を徐々に強め、体を震わせます。
    if (attackState_ == AttackState::kGustWindup) {
        const EnemyAttackDefinition& attack = GetAttackDefinition(kGustAttackId);
        const float duration = (std::max)(0.01f, attack.windupDuration);
        // ブレスの溜めは高さをつぶし、進行度に合わせて小さく震わせる。
        const float charge = std::clamp(1.0f - attackStateTimer_ / duration, 0.0f, 1.0f);
        const float flutter = std::sin(charge * 18.8495559f) * 0.035f * charge;
        targetScale = {
            baseScale_.x * (1.0f + charge * 0.28f + flutter),
            baseScale_.y * (1.0f - charge * 0.24f),
            baseScale_.z * (1.0f + charge * 0.18f - flutter),
        };

        targetRotation.z = flutter * 1.4f;
    // 連射の上昇準備では、縮んでから伸びる離陸姿勢を作ります。
    } else if (attackState_ == AttackState::kVolleyTakeoff) {
        const EnemyAttackDefinition& attack = GetAttackDefinition(kVolleyAttackId);
        const float duration = (std::max)(0.01f, attack.windupDuration);
        const float progress = std::clamp(1.0f - attackStateTimer_ / duration, 0.0f, 1.0f);
        // 離陸は先につぶれ、上昇に合わせて縦に伸びる。
        const float launchSquash = std::sin(std::clamp(progress / 0.46f, 0.0f, 1.0f) * std::numbers::pi_v<float>) * 0.19f;
        const float airborneStretch = std::sin(progress * std::numbers::pi_v<float>) * 0.17f;
        targetScale = {
            baseScale_.x * (1.0f + launchSquash - airborneStretch * 0.42f),
            baseScale_.y * (1.0f - launchSquash * 0.58f + airborneStretch),
            baseScale_.z * (1.0f + launchSquash - airborneStretch * 0.42f),
        };

        targetRotation.x = -std::sin(progress * std::numbers::pi_v<float>) * 0.10f;
    // 滞空連射中は、浮遊と発射直後の反動を同じ姿勢に合成します。
    } else if (attackState_ == AttackState::kVolleyActive) {
        // 滞空中は周期的な揺れに、弾を放った瞬間からの反動を重ねる。
        const float hoverWave = std::sin(idleTimer_ * 6.2f);
        const float recoilRate = std::clamp(volleyRecoilTimer_ / 0.18f, 0.0f, 1.0f);
        const float recoil = std::sin((1.0f - recoilRate) * std::numbers::pi_v<float>) * 0.16f;
        targetScale = {
            baseScale_.x * (1.0f + hoverWave * 0.045f + recoil),
            baseScale_.y * (1.0f - hoverWave * 0.035f - recoil * 0.54f),
            baseScale_.z * (1.0f - hoverWave * 0.025f + recoil * 0.36f),
        };

        targetRotation.x = -recoil * 0.72f;
        targetRotation.z = hoverWave * 0.055f;
    // 着地フェーズでは、下降の途中だけ体を縦に伸ばします。
    } else if (attackState_ == AttackState::kVolleyLanding) {
        const EnemyAttackDefinition& attack = GetAttackDefinition(kVolleyAttackId);
        const float duration = (std::max)(0.16f, attack.recoveryDuration);
        const float progress = std::clamp(1.0f - attackStateTimer_ / duration, 0.0f, 1.0f);
        // 下降中は着地に向けて縦に伸び、接地で基準の形へ戻す。
        const float fallingStretch = std::sin(progress * std::numbers::pi_v<float>) * 0.22f;
        targetScale = {
            baseScale_.x * (1.0f - fallingStretch * 0.38f),
            baseScale_.y * (1.0f + fallingStretch),
            baseScale_.z * (1.0f - fallingStretch * 0.38f),
        };

        targetRotation.x = 0.08f * progress;
    // ブレス発動中は、奥行き方向へ伸ばして周期的な脈動を重ねます。
    } else if (attackState_ == AttackState::kGustActive) {
        const float activeDuration = (std::max)(0.01f, GetAttackDefinition(kGustAttackId).activeDuration);
        const float progress = 1.0f - std::clamp(attackStateTimer_ / activeDuration, 0.0f, 1.0f);
        // 吹き出している間は奥行きを伸ばした姿勢を保ち、風の脈動を重ねる。
        const float pulse = std::sin(progress * 31.4159265f) * 0.045f;
        targetScale = {
            baseScale_.x * (1.12f + pulse),
            baseScale_.y * (0.78f - pulse * 0.35f),
            baseScale_.z * (1.38f - pulse * 0.60f),
        };

        targetRotation.x = -0.08f;
    // 硬直中は、解除までの進行率で反動から通常姿勢へ寄せます。
    } else if (attackState_ == AttackState::kRecover) {
        const float duration = (std::max)(0.01f, recoveryDuration_ > 0.0f ? recoveryDuration_ : 0.28f);
        const float remaining = std::clamp(attackStateTimer_ / duration, 0.0f, 1.0f);
        // 硬直時間に合わせて縦へ弾み、次の通常姿勢へ戻す。
        const float rebound = std::sin((1.0f - remaining) * std::numbers::pi_v<float>);
        targetScale = {
            baseScale_.x * (1.0f - rebound * 0.09f),
            baseScale_.y * (1.0f + rebound * 0.16f),
            baseScale_.z * (1.0f + rebound * 0.12f),
        };
    // 攻撃や硬直中でなければ、移動と接地に応じた通常の弾みを使います。
    } else {
        // 攻撃していない間は接地と移動速度を使って通常の弾みを作る。
        slimeBounceAnimator::Params params;
        params.speedForFullBounce = 1.9f;
        params.idleAmplitude = 0.09f;
        params.moveAmplitude = 0.31f;
        params.hopFrequency = 11.4f;
        params.horizontalSquash = 0.30f;
        params.verticalStretch = 0.39f;
        params.airborneStretch = 0.40f;
        targetScale = slimeBounceAnimator::MakeScale(baseScale_, GetVelocity(), idleTimer_, IsGrounded(), params);
    }

    // 姿勢に被弾反応を重ねて補間する。水平の向きは行動側が決めた角度を保つ。
    ApplyDamageReactionPose(targetScale, targetRotation);
    const float rate = (std::min)(1.0f, deltaTime * 13.0f);
    SetScale(engine::Math::Lerp(GetScale(), targetScale, rate));
    const engine::Vector3 currentRotation = GetRotation();
    SetRotation({
        currentRotation.x + (targetRotation.x - currentRotation.x) * rate,
        currentRotation.y,
        currentRotation.z + (targetRotation.z - currentRotation.z) * rate,
    });
}

void EnemyWindSlime::EmitWindBreathParticles(const engine::Vector3& origin, const engine::Vector3& direction, float range) {
    // 距離と横揺れをずらして粒子を並べ、連続した風の流れに見せる。
    const float step = (static_cast<float>(breathParticleCursor_ % kWindAnimationPhaseCount) + 0.5f) /
                       static_cast<float>(kWindAnimationPhaseCount);
    const engine::Vector3 planarDirection = NormalizePlanar(direction);
    const engine::Vector3 side = {-planarDirection.z, 0.0f, planarDirection.x};
    const float lateral = std::sin(idleTimer_ * 11.0f + step * 15.0f) * (0.08f + step * 0.34f);
    engine::Vector3 position = origin + planarDirection * (0.34f + step * range * 0.86f) + side * lateral;
    position.y += std::sin(idleTimer_ * 8.0f + step * 9.1f) * 0.12f;
    engine::Vector3 streamDirection = planarDirection + engine::Vector3{0.0f, 0.06f + step * 0.06f, 0.0f};
    streamDirection = engine::Math::Normalize(streamDirection);
    EmitDirectedWindPreset(kBreathStreamPreset, position, streamDirection, 1.25f + step * 1.05f);

    // 風粒子の3回に1回だけ射程の奥にも砂ぼこりを足します。
    if (breathParticleCursor_ % 3 == 0) {
        const engine::Vector3 dustPosition = origin + planarDirection * (range * (0.48f + step * 0.42f));
        EmitDirectedWindPreset(kBreathDustPreset, dustPosition, streamDirection, 1.0f + step * 0.65f);
    }

    ++breathParticleCursor_;
}

void EnemyWindSlime::EmitWindPreset(const char* presetName, const engine::Vector3& position) {
    // GPU粒子が未初期化なら演出だけ省き、攻撃処理は続ける。
    GpuParticleManager* particles = GpuParticleManager::GetInstance();

    // GPU粒子が初期化され、空でないプリセット名を受け取った場合に発生させます。
    if (particles && particles->IsInitialized() && presetName && presetName[0] != '\0') {
        particles->Emit(presetName, position);
    }
}

void EnemyWindSlime::EmitDirectedWindPreset(const char* presetName, const engine::Vector3& position, const engine::Vector3& direction,
                                            float speedScale) {
    // 吹き出す方向と速度倍率をプリセットへ渡し、攻撃ごとに粒子の向きを揃える。
    GpuParticleManager* particles = GpuParticleManager::GetInstance();

    // GPU粒子が使え、指定名が空でないときに方向付きの発生を依頼します。
    if (particles && particles->IsInitialized() && presetName && presetName[0] != '\0') {
        particles->EmitDirected(presetName, position, direction, speedScale);
    }
}

void EnemyWindSlime::SyncWorldCollisionRadius(float worldRadius) {
    // 見た目の伸縮を打ち消す局所半径へ換算し、ワールド上の当たり幅を維持する。
    const engine::Vector3 scale = GetScale();
    const float maxScale = (std::max)({0.001f, std::abs(scale.x), std::abs(scale.y), std::abs(scale.z)});
    SetCollisionRadius(worldRadius / maxScale);
}

void EnemyWindSlime::SyncGroundCollisionRadius() {
    // 地上行動中は通常の接触半径を使う。
    SyncWorldCollisionRadius(kGroundCollisionWorldRadius);
}

void EnemyWindSlime::SyncThrownCollisionRadius() {
    // 投擲中は、地上の待機・攻撃時より大きいワールド半径を使います。
    SyncWorldCollisionRadius(kThrownCollisionWorldRadius);
}
