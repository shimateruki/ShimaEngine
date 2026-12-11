#include "EnemySlime.h"
#include "Easing.h"
#include <numbers>
#include "game/actor/enemy/animation/SlimeBounceAnimator.h"
#include "DebrisEffectManager.h"
#include "game/system/combat/HitEffectDirector.h"
#include "CollisionConfig.h"
#include "CollisionManager.h"
#include "game/system/rules/EventManager.h"
#include "GpuParticleManager.h"
#include "MeshEffectManager.h"
#include "engine/utility/math/Math.h"

#include <DebugConsole.h>

#include <algorithm>
#include <cmath>

namespace {
constexpr const char* kDiveAttackId = "dive_slam";
constexpr const char* kChargePulseEffectPath = "Resources/json/effect/shared/effect_pink_slime_charge_pulse_ring.json";
constexpr const char* kChargeCoreEffectPath = "Resources/json/effect/player/copy/pink/effect_pink_slime_charge_core_flash.json";
constexpr const char* kChargeVortexEffectPath = "Resources/json/effect/player/copy/pink/effect_pink_slime_charge_vortex_streak.json";
constexpr const char* kLaunchRingEffectPath = "Resources/json/effect/player/copy/pink/effect_pink_slime_launch_kick_ring.json";
constexpr const char* kApexFlashEffectPath = "Resources/json/effect/player/copy/pink/effect_pink_slime_apex_focus_flash.json";
constexpr const char* kDiveTrailEffectPath = "Resources/json/effect/shared/effect_pink_slime_dive_streak.json";
constexpr const char* kLandingRingEffectPath = "Resources/json/effect/shared/effect_pink_slime_landing_burst_ring.json";
constexpr const char* kLandingCoreEffectPath = "Resources/json/effect/player/copy/pink/effect_pink_slime_landing_core_flash.json";
constexpr const char* kLandingShockArcEffectPath = "Resources/json/effect/player/copy/pink/effect_pink_slime_landing_shock_arc.json";
constexpr const char* kChargeDebrisPresetName = "player/copy/pink/pink_slime_charge_pebble_pull";
constexpr const char* kLandingDebrisPresetName = "player/copy/pink/pink_slime_landing_pebble_burst";
constexpr float kSlimeModelYawOffset = std::numbers::pi_v<float>;
constexpr float kChargePulseInterval = 0.56f;
constexpr float kChargeDebrisInterval = 0.64f;
constexpr float kChargeVortexInterval = 0.34f;
constexpr float kRiseJumpSpeed = 32.0f;
constexpr float kRiseApexMinTime = 0.16f;
constexpr float kRiseMaxDuration = 1.15f;
constexpr float kDiveDistanceSpeedRate = 0.72f;
constexpr float kDiveSteerStrength = 5.5f;
constexpr float kDiveStartDownSpeed = -16.0f;
constexpr float kDiveDropSpeed = -62.0f;
constexpr float kDiveTrailInterval = 0.12f;
constexpr float kWanderHopInterval = 1.15f;
constexpr float kLandingSquashDuration = 0.20f;

// 通常スライムの演出率を0～1へ制限します。
float Clamp01(float value) {
    // 予備動作や着地演出の進行率を描画用の範囲に収める。
    return std::clamp(value, 0.0f, 1.0f);
}



float PlanarLength(const engine::Vector3& value) {
    // 上昇や落下の速度を除き、地面に沿う移動量だけを測る。
    return std::sqrt(value.x * value.x + value.z * value.z);
}

engine::Vector3 NormalizePlanarOr(const engine::Vector3& value, const engine::Vector3& fallback) {
    // 対象と重なった瞬間も直前の向きを維持し、突進方向を失わない。
    const float length = PlanarLength(value);

    // 水平成分がほぼゼロだと向きを求められないため、呼び出し元が指定した向きを使う。
    if (length <= 0.0001f) {
        return fallback;
    }

    return {value.x / length, 0.0f, value.z / length};
}

// 演出率を0～1へ収めて二つの値を線形補間します。
float LerpFloat(float from, float to, float rate) {
    // フレームごとの補間率を制限し、低FPSでも目標値を通り越さない。
    return from + (to - from) * Clamp01(rate);
}

engine::Vector3 MakeDiveEffectRotation(const engine::Vector3& direction, float pitch) {
    // 軌跡エフェクトのYawを突進方向へ合わせ、Pitchは演出ごとに指定する。
    return {pitch, std::atan2(direction.x, direction.z), 0.0f};
}

void SpawnMeshEffectAtSafe(const char* path, const engine::Vector3& position, const engine::Vector3& rotation, const engine::Vector3& scale) {
    // 演出マネージャーがない環境では攻撃本体を止めず、表示だけ省く。
    if (auto* meshEffect = engine::MeshEffectManager::GetInstance()) {
        meshEffect->SpawnEffectAt(path, position, rotation, scale);
    }
}

// 床に投影した座標に、ワールドY方向の表示用の持ち上げ量を足す。
engine::Vector3 ResolveSlimeGroundEffectPosition(const engine::Vector3& position, float lift = 0.04f) {
    engine::Vector3 groundPosition = HitEffectDirector::ResolveGroundEffectPosition(position);
    groundPosition.y += lift;
    return groundPosition;
}

// 破片の生成点を床より少し上げつつ、衝突面としては投影先の床の高さを渡す。
void SpawnDebrisOnGroundSafe(const char* presetName, const engine::Vector3& position, float lift = 0.04f) {
    const engine::Vector3 groundPosition = HitEffectDirector::ResolveGroundEffectPosition(position);
    engine::Vector3 effectPosition = groundPosition;
    effectPosition.y += lift;

    // 破片管理が使える場合だけ床への着地を含む演出を生成する。
    if (auto* debrisEffect = engine::DebrisEffectManager::GetInstance()) {
        debrisEffect->SpawnOnGround(presetName, effectPosition, groundPosition.y);
    }
}

} // namespace

void EmitGpuPresetSafe(const char* presetName, const engine::Vector3& position) {
    // GPU粒子が未初期化のプレビューでも、攻撃処理を継続する。
    engine::GpuParticleManager* particles = engine::GpuParticleManager::GetInstance();

    // 管理オブジェクトが存在し、GPUリソースも初期化済みなら指定プリセットを発生させる。
    if (particles && particles->IsInitialized()) {
        particles->Emit(presetName, position);
    }
}

engine::Object3D* FindEnemyDamageTarget(engine::Object3D* object) {
    // 子メッシュとの接触を親の敵へたどり、ダメージ対象を統一する。
    for (engine::Object3D* current = object; current; current = current->GetParent()) {
        // 最初に見つかった敵の本体をダメージの対象として返す。
        if (dynamic_cast<BaseEnemy*>(current)) {
            return current;
        }
    }

    return nullptr;
}

void EnemySlime::Initialize(engine::Object3DCommon* common, const std::string& modelName) {
    // 攻撃設定を読み直してから見た目の変形を初期化し、配置済み個体に旧姿勢を残さない。
    BaseEnemy::Initialize(common, modelName);
    SetEnemyType("Slime");
    ReloadAttackProfile();
    ResetVisualPose();
}

void EnemySlime::ApplyManagedScale(const engine::Vector3& scale) {
    // 編集された大きさをアニメーションの基準にも反映し、次フレームに戻らないようにする。
    baseScale_ = scale;
    hasBaseScale_ = true;
    SetScale(scale);
    ResetVisualPose();
}

void EnemySlime::Update(float deltaTime) {
    // 休眠・運搬・撃破などのフレームは通常行動を重ねない。
    if (UpdateInactiveState(deltaTime)) {
        return;
    }

    // 行動で決めた状態を姿勢に反映し、その速度を基底の物理更新へ渡す。
    EnsureBaseScale();
    idleTimer_ += deltaTime;
    UpdateMoveState(deltaTime);
    ApplySlimeAnimation(deltaTime);
    BaseEnemy::Update(deltaTime);
}

bool EnemySlime::UpdateInactiveState(float deltaTime) {
    // 個別の追跡や攻撃を進めない状態を先に処理する。
    // 休眠中は予兆や行動を更新せず、BaseEnemyに更新を任せる。
    if (IsDormant()) {
        BaseEnemy::Update(deltaTime);
        return true;
    }

    // 撃破演出に入ったら、床の予兆を消してBaseEnemy側の処理に任せる。
    if (ShouldHandleDefeatEffect()) {
        HideAttackTelegraph();
        BaseEnemy::Update(deltaTime);
        return true;
    }

    // 運搬中の位置はプレイヤー側に任せ、床の予兆だけを消します。
    if (IsCarried()) {
        HideAttackTelegraph();
        return true;
    }

    // 投げられた後の復帰中は予兆を消し、通常行動へ戻るまで基底の更新だけを行う。
    if (IsThrowRecovering()) {
        HideAttackTelegraph();
        BaseEnemy::Update(deltaTime);
        return true;
    }

    // 標的または敵パラメーターが欠けると攻撃を判断できないため、姿勢と基底の更新だけを行う。
    if (!GetTarget() || !GetParameters().has_value()) {
        HideAttackTelegraph();
        // 標的がないプレビューでも待機・被弾の表示を更新し、外力による移動は基底へ任せる。
        EnsureBaseScale();
        idleTimer_ += deltaTime;
        ApplySlimeAnimation(deltaTime);
        BaseEnemy::Update(deltaTime);
        return true;
    }

    return false;
}

void EnemySlime::UpdateMoveState(float deltaTime) {
    // 標的と敵パラメーターが揃った通常フレームで、移動と攻撃が共用する距離を確定する。
    float targetDistance = 0.0f;
    const engine::Vector3 targetDirection = GetTargetPlanarDirection(&targetDistance);
    // 個体設定と共通ステータスの広い方を探知に使い、技の最大射程で上限を掛ける。
    const float detectionRange = (std::max)(GetDetectionRange(), GetParameters()->detectionRange);
    const EnemyAttackDefinition& attack = GetAttackDefinition(kDiveAttackId);
    const float effectiveDetectionRange = (std::min)(detectionRange, attack.maxRange);
    const bool canDiveAtTarget = targetDistance <= effectiveDetectionRange && targetDistance >= attack.minRange;

    // 徘徊中に発見演出を再生したフレームは、向きと速度だけを合わせて溜めの開始を待つ。
    if (moveState_ == MoveState::kWander &&
        UpdateNoticeReaction(deltaTime, targetDistance, effectiveDetectionRange, targetDirection)) {
        FaceDirection(targetDirection, deltaTime * 10.0f);
        SetVelocity({0.0f, GetVelocity().y, 0.0f});
        return;
    }

    switch (moveState_) {
    case MoveState::kWander:
    case MoveState::kCharge:
        // 接地と射程を照合し、徘徊・溜めのどちらを続けるか決める。
        UpdateGroundMovement(deltaTime, targetDirection, targetDistance, canDiveAtTarget);
        break;
    case MoveState::kRise:
        // 頂点または時間上限に達すると急降下へ渡す。
        UpdateRise(deltaTime);
        break;
    case MoveState::kDive:
        // 接地条件で硬直へ移り、空中では追尾と落下を進める。
        UpdateDive(deltaTime);
        break;
    case MoveState::kRecover:
        // 着地後は硬直が尽きるまで勢いと姿勢を戻す。
        UpdateLandingRecovery(deltaTime);
        break;
    }
}

void EnemySlime::UpdateGroundMovement(float deltaTime, const engine::Vector3& direction, float distance,
                                      bool canDiveAtTarget) {
    // 空中の通常移動から溜めや徘徊を始めず、床の予兆を消す。
    if (!IsGrounded()) {
        HideAttackTelegraph();
        return;
    }

    // 技の最小距離から実効探知距離までに標的がいる場合だけ溜める。
    if (canDiveAtTarget) {
        UpdateCharge(deltaTime, direction, distance);
    } else {
        // 近すぎるか遠すぎる場合は、溜めを解除して徘徊へ戻る。
        UpdateWander(deltaTime);
    }
}

float EnemySlime::GetBodyAttackDamage() const {
    // Player::ApplyContactDamage() が接触時に参照する威力。急降下中だけ本体に攻撃力を持たせる。
    return moveState_ == MoveState::kDive ? GetAttackDefinition(kDiveAttackId).damage : 0.0f;
}

void EnemySlime::EnsureBaseScale() {
    // 初期スケール未設定の個体だけ既定サイズを補い、編集済みの大きさは維持する。
    if (hasBaseScale_) {
        return;
    }

    baseScale_ = GetScale();
    const float maxScale = (std::max)({std::abs(baseScale_.x), std::abs(baseScale_.y), std::abs(baseScale_.z)});

    // 配置スケールの全成分が絶対値で1.2未満のときだけ、既定の大きさに置き換える。
    if (maxScale < 1.2f) {
        baseScale_ = {2.0f, 2.0f, 2.0f};
        SetScale(baseScale_);
    }

    hasBaseScale_ = true;
}

void EnemySlime::ResetVisualPose() {
    // 再配置やサイズ変更後にばねの速度を消し、前の動作の揺れを引き継がない。
    visualScale_ = {1.0f, 1.0f, 1.0f};
    visualScaleVelocity_ = {0.0f, 0.0f, 0.0f};
    visualRotation_ = {0.0f, 0.0f, 0.0f};
    visualRotationVelocity_ = {0.0f, 0.0f, 0.0f};

    // 描画側が既に作られていれば、描画側に残っていた変形も初期化する。
    if (engine::MeshRenderer* renderer = GetMeshRenderer()) {
        renderer->ResetVisualTransform();
    }
}

engine::Vector3 EnemySlime::CalculateGroundedVisualOffset(const engine::Vector3& visualScale) const {
    const engine::Model* model = GetModel();

    // モデルが目に見える底面の基準を持たない場合、補正せずゼロを返す。
    if (!model) {
        return {0.0f, 0.0f, 0.0f};
    }

    const engine::Vector3 modelCenter = model->GetCenter();
    const engine::Vector3 modelSize = model->GetSize();
    const float modelBottom = modelCenter.y - modelSize.y * 0.5f;

    // 身体を潰してもモデル底面が地面から浮かないよう、見た目だけ高さを補正する。
    return {0.0f, modelBottom * (1.0f - visualScale.y), 0.0f};
}

engine::Vector3 EnemySlime::CalculateDiveVisualOffset(const engine::Vector3& visualScale, const engine::Vector3& visualRotation) const {
    const engine::Model* model = GetModel();

    // モデルがなければ顔の位置を求められないため、補正はゼロとする。
    if (!model) {
        return {0.0f, 0.0f, 0.0f};
    }

    const engine::Vector3 modelCenter = model->GetCenter();
    const engine::Vector3 modelSize = model->GetSize();

    // ピンクスライムのモデル正面はローカル-Zです。顔側を固定し、伸びを後方へ逃がします。
    const engine::Vector3 frontAnchor = {modelCenter.x, modelCenter.y, modelCenter.z - modelSize.z * 0.5f};
    const engine::Matrix4x4 visualMatrix = engine::Math::MakeAffineMatrix(visualScale, visualRotation, {0.0f, 0.0f, 0.0f});
    const engine::Vector3 deformedAnchor = engine::Math::Transform(frontAnchor, visualMatrix);
    return frontAnchor - deformedAnchor;
}

const char* EnemySlime::GetDebugMoveStateName() const {
    // 内部状態をプレビューで識別できる短い表示名へ変換する。
    switch (moveState_) {
    case MoveState::kCharge:
        return "溜め";

    case MoveState::kRise:
        return "上昇";

    case MoveState::kDive:
        return "突進";

    case MoveState::kRecover:
        return "着地反発";

    case MoveState::kWander:
    default:
        return "待機・移動";
    }
}

engine::Vector3 EnemySlime::GetTargetPlanarDirection(float* outDistance) const {
    // 距離は水平面で測り、対象不在なら現在向きを返して攻撃方向を安定させる。
    if (!GetTarget()) {
        // 距離を受け取る引数がある場合は、標的不在を0として返す。
        if (outDistance) {
            *outDistance = 0.0f;
        }

        return GetFacingPlanarDirection();
    }

    engine::Vector3 myPos = GetTranslate();
    engine::Vector3 targetPos = GetTarget()->GetWorldPosition();
    targetPos.y = myPos.y;
    engine::Vector3 toTarget = targetPos - myPos;
    toTarget.y = 0.0f;

    const float distance = PlanarLength(toTarget);

    // 距離の受け取り先が指定されていればワールド座標上の水平距離を書き込む。
    if (outDistance) {
        *outDistance = distance;
    }

    return NormalizePlanarOr(toTarget, GetFacingPlanarDirection());
}

engine::Vector3 EnemySlime::GetFacingPlanarDirection() const {
    // モデルの正面がローカル-Zなので、ワールドYawから半回転分を差し引く。
    const float yaw = GetRotation().y - kSlimeModelYawOffset;
    return {std::sin(yaw), 0.0f, std::cos(yaw)};
}

void EnemySlime::FaceDirection(const engine::Vector3& direction, float turnRate) {
    // 最短角補間で対象へ向け、±π付近で長回りしないようにする。
    const float length = PlanarLength(direction);

    // 水平の向きを決められないときは現在のYawを保持する。
    if (length <= 0.0001f) {
        return;
    }

    static engine::Math sMath;
    const float targetYaw = std::atan2(direction.x, direction.z) + kSlimeModelYawOffset;
    SetRotationY(sMath.LerpShortAngle(GetRotation().y, targetYaw, Clamp01(turnRate)));
}

void EnemySlime::UpdateWander(float deltaTime) {
    // 攻撃用タイマーを消して巡回へ戻し、移動中は一定間隔で小さく跳ねる。
    HideAttackTelegraph();
    moveState_ = MoveState::kWander;
    chargeTimer_ = 0.0f;
    riseTimer_ = 0.0f;
    diveTimer_ = 0.0f;
    chargeEffectTimer_ = 0.0f;
    chargeDebrisTimer_ = 0.0f;
    chargeVortexTimer_ = 0.0f;
    diveTrailTimer_ = 0.0f;
    attackWarningTriggered_ = false;

    const float wanderSpeed = (std::max)(1.35f, GetParameters()->speed * 3.0f);
    engine::Vector3 wanderVelocity = CalculateWanderVelocity(deltaTime, wanderSpeed, 0.65f);
    engine::Vector3 wanderDirection = NormalizePlanarOr(wanderVelocity, GetFacingPlanarDirection());
    const float wanderPlanarSpeed = PlanarLength(wanderVelocity);

    // 巡回速度が0.05を超えたときだけ、移動方向へ向き直る。
    if (wanderPlanarSpeed > 0.05f) {
        FaceDirection(wanderDirection, 0.08f);
    }

    jumpTimer_ += deltaTime;

    // 小跳びの間隔が経過し、巡回の移動方向もある場合に跳躍を始める。
    if (jumpTimer_ >= kWanderHopInterval && wanderPlanarSpeed > 0.05f) {
        const float jumpPower = GetParameters()->jumpPower > 0.0f ? GetParameters()->jumpPower * 0.46f : 7.5f;
        SetVelocityX(wanderDirection.x * wanderSpeed);
        SetVelocityZ(wanderDirection.z * wanderSpeed);
        SetVelocityY(jumpPower);
        jumpTimer_ = 0.0f;
        return;
    }

    // 跳躍を始めないフレームでは、残っている水平速度を減衰させる。
    SetVelocityX(GetVelocity().x * (0.82f));
    SetVelocityZ(GetVelocity().z * (0.82f));
}

void EnemySlime::UpdateCharge(float deltaTime, const engine::Vector3& direction, float distance) {
    // 進行率に応じて突進予定線と演出を強め、警告の後に上昇へ切り替える。
    moveState_ = MoveState::kCharge;
    jumpTimer_ = 0.0f;
    diveDirection_ = NormalizePlanarOr(direction, diveDirection_);

    const EnemyAttackDefinition& attack = GetAttackDefinition(kDiveAttackId);
    const float chargeDuration = (std::max)(0.01f, attack.windupDuration);
    const float chargeRate = Clamp01(chargeTimer_ / chargeDuration);
    // 床へ投影した位置に突進の幅と到達予定を表示します。
    const engine::Vector3 telegraphCenter = ResolveSlimeGroundEffectPosition(GetTranslate(), 0.05f);
    const float predictedDistance =
        std::clamp(distance + attack.radius, (std::max)(2.4f, attack.minRange), attack.maxRange);
    ShowAttackTelegraphLine(telegraphCenter, diveDirection_, predictedDistance, attack.radius * 2.0f, chargeRate,
                            {1.0f, 0.24f, 0.76f, 0.84f});
    SpawnChargePulseEffect(deltaTime, chargeRate);
    SpawnChargeDebrisEffect(deltaTime, chargeRate);
    SpawnChargeVortexEffect(deltaTime, chargeRate);
    FaceDirection(diveDirection_, 0.11f + chargeRate * 0.10f);

    // 溜めの間は水平に移動させず、今のフレームの経過時間を積む。
    SetVelocityX(0.0f);
    SetVelocityZ(0.0f);
    chargeTimer_ += deltaTime;

    // 警告の強調は設定の残り時間に入った時の一回に限り、溜めの満了後に飛びます。
    const float remainingChargeTime = (std::max)(0.0f, chargeDuration - chargeTimer_);

    // 警告が未発動で、残り時間が設定の先行秒数以下になった場合だけ強調する。
    if (!attackWarningTriggered_ && remainingChargeTime <= attack.warningLeadTime) {
        TriggerAttackTelegraphCue({1.0f, 0.34f, 0.78f, 1.0f});
        attackWarningTriggered_ = true;
    }

    // 溜めが満了したフレームにBeginRiseで離陸させる。
    if (chargeTimer_ >= chargeDuration) {
        BeginRise(diveDirection_);
    }
}

void EnemySlime::BeginRise(const engine::Vector3& direction) {
    // 予兆を消して水平速度を止め、上昇と落下を別段階にする。
    moveState_ = MoveState::kRise;
    chargeTimer_ = 0.0f;
    riseTimer_ = 0.0f;
    diveTimer_ = 0.0f;
    chargeEffectTimer_ = 0.0f;
    chargeDebrisTimer_ = 0.0f;
    chargeVortexTimer_ = 0.0f;
    diveTrailTimer_ = 0.0f;
    landingSquashTimer_ = 0.0f;
    diveDirection_ = NormalizePlanarOr(direction, GetFacingPlanarDirection());

    // 床の予兆を消したうえで、離陸地点に発射直前の見た目を出す。
    HideAttackTelegraph();
    SpawnLaunchEffect();

    // 接地状態を解除し、真上向きの初速を与えて上昇を始める。
    SetGrounded(false);
    SetVelocityX(0.0f);
    SetVelocityZ(0.0f);
    SetVelocityY((std::max)(kRiseJumpSpeed, GetParameters().has_value() ? GetParameters()->jumpPower * 1.55f : 0.0f));
    FaceDirection(diveDirection_, 1.0f);
}

void EnemySlime::UpdateRise(float deltaTime) {
    // 上昇中は対象方向を追い直し、頂点到達か時間上限で突進へ移る。
    HideAttackTelegraph();
    riseTimer_ += deltaTime;

    float distance = 0.0f;
    engine::Vector3 targetDirection = GetTargetPlanarDirection(&distance);
    diveDirection_ = NormalizePlanarOr(targetDirection, diveDirection_);

    FaceDirection(diveDirection_, 0.16f);
    SetVelocityX(GetVelocity().x * (0.58f));
    SetVelocityZ(GetVelocity().z * (0.58f));

    const bool reachedApex = riseTimer_ >= kRiseApexMinTime && GetVelocity().y <= 0.0f;
    const bool forcedDive = riseTimer_ >= kRiseMaxDuration;

    // 最低時間を過ぎて上向き速度がなくなったか、上昇時間が上限に達した場合は突進へ移る。
    if (reachedApex || forcedDive) {
        SpawnApexEffect();
        BeginDive(diveDirection_, distance);
    }
}

void EnemySlime::BeginDive(const engine::Vector3& direction, float distance) {
    // 対象距離と攻撃JSONの速度範囲から突進速度を決め、下向き速度で開始する。
    moveState_ = MoveState::kDive;
    chargeTimer_ = 0.0f;
    diveTimer_ = 0.0f;
    chargeEffectTimer_ = 0.0f;
    chargeDebrisTimer_ = 0.0f;
    chargeVortexTimer_ = 0.0f;
    diveTrailTimer_ = 0.0f;
    landingSquashTimer_ = 0.0f;
    HideAttackTelegraph();
    diveDirection_ = NormalizePlanarOr(direction, GetFacingPlanarDirection());

    // 離れた標的ほど初速を上げる。敵の移動設定も加味し、攻撃設定の速度範囲に収める。
    const float speedFromDistance = distance * kDiveDistanceSpeedRate;
    const float speedFromStatus = GetParameters().has_value() ? GetParameters()->speed * 2.0f : 0.0f;
    const EnemyAttackDefinition& attack = GetAttackDefinition(kDiveAttackId);
    diveSpeed_ = std::clamp(attack.minSpeed + speedFromDistance + speedFromStatus, attack.minSpeed, attack.maxSpeed);

    // 確定した向きと初速を適用し、下向きの移動を始める。
    SetVelocityX(diveDirection_.x * diveSpeed_);
    SetVelocityZ(diveDirection_.z * diveSpeed_);
    SetVelocityY(kDiveStartDownSpeed);
    FaceDirection(diveDirection_, 1.0f);
}

void EnemySlime::UpdateDive(float deltaTime) {
    // 飛び始めの接地を拾わないよう、最低滞空時間を過ぎて下向きに接地した場合だけ硬直へ移る。
    if (IsGrounded() && diveTimer_ > 0.18f && GetVelocity().y <= 0.0f) {
        BeginLandingRecovery();
        // 着地を検出したフレームから硬直の時間を進め、急降下の速度は重ねない。
        UpdateLandingRecovery(deltaTime);
        return;
    }

    // 空中では横方向の追尾と落下加速を別々に補間し、軌跡の表示間隔もここで進める。
    HideAttackTelegraph();
    diveTimer_ += deltaTime;
    SpawnDiveTrailEffect(deltaTime);

    float distance = 0.0f;
    engine::Vector3 targetDirection = GetTargetPlanarDirection(&distance);

    // 水平距離が0.65を超える間だけ追尾し、通過直前に急旋回しないようにする。
    if (distance > 0.65f) {
        const float steerRate = deltaTime * kDiveSteerStrength;
        engine::Vector3 blended = {LerpFloat(diveDirection_.x, targetDirection.x, steerRate), 0.0f,
                           LerpFloat(diveDirection_.z, targetDirection.z, steerRate)};
        diveDirection_ = NormalizePlanarOr(blended, diveDirection_);
        FaceDirection(diveDirection_, 0.22f);
    }

    // 水平速度は設定の攻撃時間に対する進行率に合わせ、前半から後半へ加速する。
    const float activeDuration = (std::max)(0.01f, GetAttackDefinition(kDiveAttackId).activeDuration);
    const float curveRate = engine::Easing::SmoothStep01(diveTimer_ / activeDuration);
    const float targetSpeed = diveSpeed_ * (1.0f + curveRate * 0.34f);
    const float velocityRate = deltaTime * (kDiveSteerStrength + curveRate * 5.5f);
    SetVelocityX(LerpFloat(GetVelocity().x, diveDirection_.x * targetSpeed, velocityRate));
    SetVelocityZ(LerpFloat(GetVelocity().z, diveDirection_.z * targetSpeed, velocityRate));

    const float diveRate = engine::Easing::SmoothStep01(diveTimer_ / activeDuration);
    // 突進開始時の下向き速度から終盤の目標速度へ近づけ、横方向の追尾と独立して落下を加速します。
    const float targetYSpeed = LerpFloat(kDiveStartDownSpeed, kDiveDropSpeed, diveRate);
    SetVelocityY(LerpFloat(GetVelocity().y, targetYSpeed, deltaTime * 22.0f));

    // 設定上の攻撃時間を超えても着地までは突進を続けるため、演出の経過時間だけ上限に留める。
    if (diveTimer_ > activeDuration) {
        diveTimer_ = activeDuration;
    }
}

void EnemySlime::BeginLandingRecovery() {
    // 着地の衝撃を一度だけ出し、硬直中は水平速度を落として再突進を防ぐ。
    moveState_ = MoveState::kRecover;
    recoverTimer_ = GetAttackDefinition(kDiveAttackId).recoveryDuration;
    landingSquashTimer_ = kLandingSquashDuration;
    chargeTimer_ = 0.0f;
    riseTimer_ = 0.0f;
    diveTimer_ = 0.0f;
    chargeEffectTimer_ = 0.0f;
    chargeDebrisTimer_ = 0.0f;
    chargeVortexTimer_ = 0.0f;
    diveTrailTimer_ = 0.0f;
    // 着地の演出を発生させ、この時点の水平速度を一度大きく落とす。
    SpawnLandingEffect();
    SetVelocityX(GetVelocity().x * (0.34f));
    SetVelocityZ(GetVelocity().z * (0.34f));

    // 着地点へ向かう負の縦速度だけを止める。
    if (GetVelocity().y < 0.0f) {
        SetVelocityY(0.0f);
    }
}

void EnemySlime::UpdateLandingRecovery(float deltaTime) {
    // 着地のつぶれと硬直を減衰させ、終了後に巡回へ戻す。
    HideAttackTelegraph();
    recoverTimer_ = (std::max)(0.0f, recoverTimer_ - deltaTime);
    landingSquashTimer_ = (std::max)(0.0f, landingSquashTimer_ - deltaTime);
    SetVelocityX(GetVelocity().x * (0.62f));
    SetVelocityZ(GetVelocity().z * (0.62f));

    // 硬直の残り時間がなくなったら、次の更新で行動を選べるようにする。
    if (recoverTimer_ <= 0.0f) {
        moveState_ = MoveState::kWander;
    }
}

void EnemySlime::SpawnChargePulseEffect(float deltaTime, float chargeRate) {
    // 溜め始めは静かにし、後半ほど床の輪と本体の閃光を追加する。
    if (chargeRate < 0.26f) {
        return;
    }

    chargeEffectTimer_ += deltaTime;
    const float interval = (std::max)(0.34f, kChargePulseInterval - chargeRate * 0.12f);

    // 今回の輪を出す間隔に届いていなければ、床にも本体にも新しい演出を出さない。
    if (chargeEffectTimer_ < interval) {
        return;
    }

    chargeEffectTimer_ = 0.0f;

    engine::Vector3 position = ResolveSlimeGroundEffectPosition(GetTranslate(), 0.06f);
    const float scale = 0.84f + chargeRate * 0.82f;
    const EnemyAttackDefinition& attack = GetAttackDefinition(kDiveAttackId);
    const char* windupVfx = attack.windupVfx.empty() ? kChargePulseEffectPath : attack.windupVfx.c_str();
    SpawnMeshEffectAtSafe(windupVfx, position, {0.0f, 0.0f, 0.0f}, {scale, 0.9f, scale});

    // 溜めが52%を超えたときは、床の輪に加えて胴の高さに閃光を置く。
    if (chargeRate > 0.52f) {
        engine::Vector3 corePosition = GetTranslate();
        corePosition.y += (std::max)(0.45f, GetScale().y * 0.28f);
        const float coreScale = 0.34f + chargeRate * 0.42f;
        SpawnMeshEffectAtSafe(kChargeCoreEffectPath, corePosition, MakeDiveEffectRotation(diveDirection_, -0.10f),
                              {coreScale, coreScale, coreScale});
    }
}

void EnemySlime::SpawnChargeDebrisEffect(float deltaTime, float chargeRate) {
    // 地面の小石は独立した間隔で発生させ、輪の演出と同時に大量生成しない。
    if (chargeRate < 0.18f) {
        return;
    }

    chargeDebrisTimer_ += deltaTime;
    const float interval = (std::max)(0.38f, kChargeDebrisInterval - chargeRate * 0.12f);

    // 小石用の間隔が満了するまで、前回の破片の演出を継続させる。
    if (chargeDebrisTimer_ < interval) {
        return;
    }

    chargeDebrisTimer_ = 0.0f;

    SpawnDebrisOnGroundSafe(kChargeDebrisPresetName, GetTranslate(), 0.04f);
}

void EnemySlime::SpawnChargeVortexEffect(float deltaTime, float chargeRate) {
    // 本体の周囲に回転する軌跡を配置し、中心へ向く姿勢を毎回計算する。
    // 溜めが42%に届くまでは軌跡の発生間隔を数え始めない。
    if (chargeRate < 0.42f) {
        return;
    }

    chargeVortexTimer_ += deltaTime;
    const float interval = (std::max)(0.22f, kChargeVortexInterval - chargeRate * 0.05f);

    // 軌跡用の間隔を過ぎたフレームだけ、新しい一筋を生成する。
    if (chargeVortexTimer_ < interval) {
        return;
    }

    chargeVortexTimer_ = 0.0f;

    // 床からの高さと回転角を溜めの進捗に合わせ、中心へ向く位置と角度を作る。
    const engine::Vector3 center = ResolveSlimeGroundEffectPosition(GetTranslate(), 0.30f + chargeRate * 0.24f);
    const float baseAngle = idleTimer_ * (7.4f + chargeRate * 3.2f);
    const float radius = (std::max)(0.48f, 1.20f - chargeRate * 0.34f + std::sin(idleTimer_ * 13.0f) * 0.08f);
    const float scale = 0.54f + chargeRate * 0.30f;

    engine::Vector3 position = center;
    position.x += std::cos(baseAngle) * radius;
    position.z += std::sin(baseAngle) * radius;
    engine::Vector3 toCenter = {center.x - position.x, 0.0f, center.z - position.z};
    SpawnMeshEffectAtSafe(kChargeVortexEffectPath, position, MakeDiveEffectRotation(toCenter, -0.18f),
                          {scale, scale, 1.12f + chargeRate * 0.46f});
}

void EnemySlime::SpawnLaunchEffect() {
    // 地面から離れる瞬間だけ、足元に蹴り出しの輪を置く。
    engine::Vector3 position = ResolveSlimeGroundEffectPosition(GetTranslate(), 0.08f);
    SpawnMeshEffectAtSafe(kLaunchRingEffectPath, position, {0.0f, 0.0f, 0.0f}, {1.15f, 0.9f, 1.15f});
}

void EnemySlime::SpawnApexEffect() {
    // 上昇の頂点で視線を集め、落下攻撃への切り替わりを見せる。
    engine::Vector3 position = GetTranslate();
    position.y += 0.28f;
    SpawnMeshEffectAtSafe(kApexFlashEffectPath, position, MakeDiveEffectRotation(diveDirection_, -0.18f),
                          {0.82f, 0.82f, 0.82f});
}

void EnemySlime::SpawnDiveTrailEffect(float deltaTime) {
    // 移動方向の後方へ一定間隔で軌跡を出し、突進が進むほど長くする。
    diveTrailTimer_ -= deltaTime;

    // 次の軌跡まで残り時間があれば、今回は生成しない。
    if (diveTrailTimer_ > 0.0f) {
        return;
    }

    diveTrailTimer_ = kDiveTrailInterval;

    // 新しい軌跡は敵の後方に置き、突進の進捗に応じて長くする。
    engine::Vector3 position = GetTranslate();
    position.x -= diveDirection_.x * 0.52f;
    position.y += 0.22f;
    position.z -= diveDirection_.z * 0.52f;
    const EnemyAttackDefinition& attack = GetAttackDefinition(kDiveAttackId);
    const float activeDuration = (std::max)(0.01f, attack.activeDuration);
    const float diveRate = engine::Easing::SmoothStep01(diveTimer_ / activeDuration);
    const float scaleZ = 1.35f + diveRate * 0.80f;
    const char* activeVfx = attack.activeVfx.empty() ? kDiveTrailEffectPath : attack.activeVfx.c_str();
    SpawnMeshEffectAtSafe(activeVfx, position, MakeDiveEffectRotation(diveDirection_, -0.52f), {0.58f, 0.58f, scaleZ});
}

void EnemySlime::SpawnLandingEffect() {
    // 床の破片・輪と本体の閃光を同じ着地点から発生させる。
    engine::Vector3 position = ResolveSlimeGroundEffectPosition(GetTranslate(), 0.06f);
    SpawnDebrisOnGroundSafe(kLandingDebrisPresetName, GetTranslate(), 0.05f);
    const EnemyAttackDefinition& attack = GetAttackDefinition(kDiveAttackId);
    const char* impactVfx = attack.impactVfx.empty() ? kLandingRingEffectPath : attack.impactVfx.c_str();
    SpawnMeshEffectAtSafe(impactVfx, position, {0.0f, 0.0f, 0.0f}, {1.85f, 0.95f, 1.85f});
    // 閃光は床から浮かせ、衝撃の弧は突進方向とそれに直交する方向へ出す。
    engine::Vector3 flashPosition = position;
    flashPosition.y += 0.34f;
    SpawnMeshEffectAtSafe(kLandingCoreEffectPath, flashPosition, MakeDiveEffectRotation(diveDirection_, -0.42f),
                          {1.10f, 1.10f, 1.10f});
    SpawnMeshEffectAtSafe(kLandingShockArcEffectPath, position, MakeDiveEffectRotation(diveDirection_, -0.04f),
                          {1.42f, 1.42f, 1.42f});
    SpawnMeshEffectAtSafe(kLandingShockArcEffectPath, position,
                          MakeDiveEffectRotation({-diveDirection_.z, 0.0f, diveDirection_.x}, -0.04f),
                          {1.16f, 1.16f, 1.16f});
}

void EnemySlime::ApplySlimeAnimation(float deltaTime) {
    // 行動ごとの目標変形を作り、ばねで補間して物理判定を変えずに見た目だけ動かす。
    engine::Vector3 targetVisualScale = {1.0f, 1.0f, 1.0f};
    engine::Vector3 targetVisualRotation = engine::Vector3::kZero;
    slimeBounceAnimator::Params bounceParams;
    bounceParams.speedForFullBounce = 2.2f;
    bounceParams.idleAmplitude = 0.055f;
    bounceParams.moveAmplitude = 0.22f;
    bounceParams.hopFrequency = 11.2f;
    bounceParams.horizontalSquash = 0.24f;
    bounceParams.verticalStretch = 0.31f;
    bounceParams.airborneStretch = 0.30f;

    // 共通Animatorの絶対スケールを表示用の倍率へ戻し、配置時のbaseScaleを二重に掛けない。
    const auto toVisualScale = [this](const engine::Vector3& absoluteScale) {
        return engine::Vector3{std::abs(baseScale_.x) > 0.0001f ? absoluteScale.x / baseScale_.x : 1.0f,
                       std::abs(baseScale_.y) > 0.0001f ? absoluteScale.y / baseScale_.y : 1.0f,
                       std::abs(baseScale_.z) > 0.0001f ? absoluteScale.z / baseScale_.z : 1.0f};
    };

    if (moveState_ == MoveState::kCharge) {
        // 溜めが深くなるほど縦に縮め、離陸直前の踏ん張りを見せます。
        const float windupDuration = (std::max)(0.01f, GetAttackDefinition(kDiveAttackId).windupDuration);
        const float chargeRate = engine::Easing::SmoothStep01(chargeTimer_ / windupDuration);
        const float finalCompression = engine::Easing::SmoothStep01((chargeRate - 0.76f) / 0.24f);
        const float tremble = std::sin(idleTimer_ * 31.0f) * 0.018f * chargeRate;
        targetVisualScale = {1.0f + chargeRate * 0.25f + finalCompression * 0.08f + tremble,
                             1.0f - chargeRate * 0.24f - finalCompression * 0.12f,
                             1.0f + chargeRate * 0.21f + finalCompression * 0.07f - tremble * 0.70f};
        const float wobble = std::sin(idleTimer_ * 27.0f) * chargeRate * 0.055f;
        targetVisualRotation.x = -diveDirection_.z * wobble;
        targetVisualRotation.z = diveDirection_.x * wobble;
    } else if (moveState_ == MoveState::kRise) {
        // 離陸直後の勢いと上昇速度に合わせ、頭上方向への伸びを作ります。
        const float release = 1.0f - engine::Easing::SmoothStep01(riseTimer_ / 0.30f);
        const float verticalSpeedRate = Clamp01(std::abs(GetVelocity().y) / kRiseJumpSpeed);
        const float riseStretch = 0.34f + verticalSpeedRate * 0.16f + release * 0.10f;
        targetVisualScale = {1.0f - riseStretch * 0.42f, 1.0f + riseStretch, 1.0f - riseStretch * 0.34f};
        targetVisualRotation.x = -0.08f * release;
    } else if (moveState_ == MoveState::kDive) {
        // 速度と進行度で進行方向に伸ばし、横幅は逆平方根で抑えて体積の急増を防ぐ。
        const float activeDuration = (std::max)(0.01f, GetAttackDefinition(kDiveAttackId).activeDuration);
        const float divePose = engine::Easing::SmoothStep01(diveTimer_ / activeDuration);
        const float planarSpeed = PlanarLength(GetVelocity());
        const float totalSpeed = std::sqrt(planarSpeed * planarSpeed + GetVelocity().y * GetVelocity().y);
        const float speedRate = Clamp01((totalSpeed - 18.0f) / 38.0f);
        const float stretchRate = 0.52f + divePose * 0.48f;
        const float longitudinalScale = 1.38f + stretchRate * 0.38f + speedRate * 0.16f;
        const float crossScale = 1.0f / std::sqrt(longitudinalScale);
        const float flutter = std::sin(diveTimer_ * 42.0f) * 0.025f * divePose;
        targetVisualScale = {crossScale + flutter, crossScale * 0.94f - flutter * 0.45f, longitudinalScale};
        const float flightPitch = std::atan2(GetVelocity().y, (std::max)(planarSpeed, 0.001f));
        targetVisualRotation.x = std::clamp(flightPitch, -1.10f, 0.30f);
        targetVisualRotation.z = flutter * 1.8f;
    } else if (moveState_ == MoveState::kRecover) {
        // 着地時の潰れから一度伸び、その後通常形へ戻る三段階の反動を作る。
        const float recoveryDuration = (std::max)(0.01f, GetAttackDefinition(kDiveAttackId).recoveryDuration);
        const float recoveryProgress = Clamp01((recoveryDuration - recoverTimer_) / recoveryDuration);

        // 着地直後は縦につぶれた姿勢から少し高さを取り戻す。
        if (recoveryProgress < 0.30f) {
            const float phase = engine::Easing::SmoothStep01(recoveryProgress / 0.30f);
            targetVisualScale = {LerpFloat(1.40f, 1.23f, phase), LerpFloat(0.56f, 0.72f, phase),
                                 LerpFloat(1.32f, 1.18f, phase)};
        // 中盤は反動を強め、横幅を絞って一度上へ伸ばす。
        } else if (recoveryProgress < 0.64f) {
            const float phase = engine::Easing::SmoothStep01((recoveryProgress - 0.30f) / 0.34f);
            targetVisualScale = {LerpFloat(1.23f, 0.92f, phase), LerpFloat(0.72f, 1.24f, phase),
                                 LerpFloat(1.18f, 0.94f, phase)};
        // 硬直の後半で伸びを減らして元の寸法に戻す。
        } else {
            const float phase = engine::Easing::SmoothStep01((recoveryProgress - 0.64f) / 0.36f);
            targetVisualScale = {LerpFloat(0.92f, 1.0f, phase), LerpFloat(1.24f, 1.0f, phase),
                                 LerpFloat(0.94f, 1.0f, phase)};
        }

        const float shake = std::sin(idleTimer_ * 34.0f) * (1.0f - recoveryProgress) * 0.055f;
        targetVisualRotation.x = -diveDirection_.z * shake;
        targetVisualRotation.z = diveDirection_.x * shake;
    } else if (!IsGrounded()) {
        // 攻撃動作に該当しない空中姿勢は、共通の跳ねアニメーションを使います。
        targetVisualScale =
            toVisualScale(slimeBounceAnimator::MakeScale(baseScale_, GetVelocity(), idleTimer_, false, bounceParams));
    // 通常行動で接地している場合は、共通アニメーションの接地版を使う。
    } else {
        targetVisualScale =
            toVisualScale(slimeBounceAnimator::MakeScale(baseScale_, GetVelocity(), idleTimer_, true, bounceParams));
    }

    // 目標の拡縮率に上限と下限を設けてからばねを進める。
    targetVisualScale.x = std::clamp(targetVisualScale.x, 0.58f, 1.45f);
    targetVisualScale.y = std::clamp(targetVisualScale.y, 0.48f, 1.55f);
    targetVisualScale.z = std::clamp(targetVisualScale.z, 0.62f, 1.96f);

    // 拡縮と傾きに別の減衰を掛け、行動状態を切り替えても見た目が急変しないようにします。
    slimeBounceAnimator::StepDampedSpring(visualScale_, visualScaleVelocity_, targetVisualScale, deltaTime, 23.0f,
                                          0.58f);
    slimeBounceAnimator::StepDampedSpring(visualRotation_, visualRotationVelocity_, targetVisualRotation, deltaTime,
                                          21.0f, 0.68f);

    visualScale_.x = std::clamp(visualScale_.x, 0.58f, 1.50f);
    visualScale_.y = std::clamp(visualScale_.y, 0.44f, 1.60f);
    visualScale_.z = std::clamp(visualScale_.z, 0.58f, 2.02f);

    // 被弾の変形をばねの現在値に重ねます。ばね自体の状態には被弾姿勢を持ち越しません。
    engine::Vector3 renderedScale = visualScale_;
    engine::Vector3 renderedRotation = visualRotation_;
    engine::Vector3 reactionOffset = engine::Vector3::kZero;
    ApplyDamageReactionPose(renderedScale, renderedRotation, &reactionOffset);
    renderedScale.x = std::clamp(renderedScale.x, 0.52f, 1.58f);
    renderedScale.y = std::clamp(renderedScale.y, 0.40f, 1.68f);
    renderedScale.z = std::clamp(renderedScale.z, 0.52f, 2.10f);

    // 実体の寸法は配置時の値へ戻し、向きは水平回転だけを残す。
    SetScale(baseScale_);
    const float yaw = GetRotation().y;
    SetRotation({0.0f, yaw, 0.0f});

    // 描画側だけを補正します。突進では顔側、接地中は底面を固定して身体の伸縮を見せます。
    if (engine::MeshRenderer* renderer = GetMeshRenderer()) {
        const bool keepGroundContact =
            IsGrounded() || moveState_ == MoveState::kCharge || moveState_ == MoveState::kRecover;
        engine::Vector3 visualOffset = engine::Vector3::kZero;

        // 突進中はモデルの前端を固定し、変形量だけ後ろへ逃がす。
        if (moveState_ == MoveState::kDive) {
            visualOffset = CalculateDiveVisualOffset(renderedScale, renderedRotation);
        // 突進以外の接地姿勢では、底面の高さを基準に補正する。
        } else if (keepGroundContact) {
            visualOffset = CalculateGroundedVisualOffset(renderedScale);
        }

        visualOffset.x += reactionOffset.x;
        visualOffset.y += reactionOffset.y;
        visualOffset.z += reactionOffset.z;
        renderer->SetVisualTransform(renderedScale, renderedRotation, visualOffset);
    }
}

std::unique_ptr<engine::Object3D> EnemySlime::Clone() const {
    // 新しい個体を初期化してから、シーン内の配置設定と攻撃対象を引き継ぐ。
    auto newSlime = std::make_unique<EnemySlime>();
    newSlime->Initialize(GetObjectCommon(), this->GetModelName());
    newSlime->CopyFrom(this);
    newSlime->SetTarget(this->GetTarget());
    newSlime->SetDetectionRange(this->GetDetectionRange());
    return newSlime;
}
