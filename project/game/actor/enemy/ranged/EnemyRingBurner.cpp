#define NOMINMAX
#include "engine/graphics/3d/material/MaterialType.h"
#include <cstdint>
#include "EnemyRingBurner.h"
#include "engine/editor/properties/ObjectPropertyDefinition.h"
#include "Easing.h"
#include <numbers>
#include "game/system/scene/SceneGameplayAccess.h"

#include "CollisionConfig.h"
#include "game/system/rules/EventManager.h"
#include "GpuParticleManager.h"
#include "game/system/combat/HitEffectDirector.h"
#include "MeshEffectManager.h"
#include "Player.h"
#include "SceneManager.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>

namespace {
constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kModelHeight = 1.46f;
constexpr float kTopRadius = 1.05f;
constexpr float kWaveStartRadiusRatio = 1.60f / 11.0f;

// 倍率1の波の寿命。表示エフェクトにも同じ実行時の秒数を渡します。
constexpr float kWaveDuration = 3.6f;
constexpr float kWaveLaunchDuration = 0.14f;
constexpr float kRecoveryDuration = 0.62f;
constexpr float kSuppressedReleaseDuration = 4.0f;
constexpr float kWaveBandHalfWidth = 0.72f;
constexpr float kWaveJumpClearHeight = 1.52f;
constexpr float kWaveDamage = 1.0f;
constexpr const char* kWaveLaunchEffect = "Resources/json/effect/enemy/ring_burner/effect_ring_burner_launch.json";
constexpr const char* kChargeEffect = "Resources/json/effect/enemy/ring_burner/effect_ring_burner_charge.json";
constexpr const char* kWaveEffect = "Resources/json/effect/enemy/ring_burner/effect_ring_burner_wave.json";
constexpr const char* kWaveHeatEffect = "Resources/json/effect/enemy/ring_burner/effect_ring_burner_wave_heat.json";
constexpr const char* kChargeParticle = "enemy/ring_burner/ring_burner_charge_sparks";
constexpr const char* kFireParticle = "enemy/ring_burner/ring_burner_discharge_embers";



float PlanarDistance(const engine::Vector3& first, const engine::Vector3& second) {
    // 床を伝う輪の判定では高さを距離から除き、高さは別条件で調べる。
    const float x = first.x - second.x;
    const float z = first.z - second.z;
    return std::sqrt(x * x + z * z);
}

engine::Vector3 NormalizePlanar(const engine::Vector3& value) {
    // 完全に重なった対象にも一定方向の押し出しを与える。
    const float length = std::sqrt(value.x * value.x + value.z * value.z);

    // 対象と水平位置がほとんど同じなら、ゼロ除算を避けるためワールドの+Zを使う。
    if (length <= 0.001f) {
        return {0.0f, 0.0f, 1.0f};
    }

    return {value.x / length, 0.0f, value.z / length};
}
} // namespace

// 状態ごとの進行と姿勢を同じ実装へ集めます。State の数値は Replay JSON と互換に保ちます。
class EnemyRingBurner::StateBehavior {
  public:
    virtual ~StateBehavior() = default;
    virtual void Enter(EnemyRingBurner&) const {
        // 入場処理がない状態では何も変更しない。
    }

    virtual void Update(EnemyRingBurner& owner, float deltaTime, float targetDistance, float detectRange) const = 0;
    virtual void ApplyVisualPose(const EnemyRingBurner& owner, engine::Vector3& scale, engine::Vector4& color,
                                 float& emissive) const = 0;
    virtual void Exit(EnemyRingBurner&) const {
        // 退出処理が必要な状態だけで演出を回収する。
    }
};

/// <summary>待機中の呼吸演出を行い、対象が射程に入ると充填状態へ移る。</summary>
class EnemyRingBurner::IdleBehavior final : public StateBehavior {
  public:
    void Update(EnemyRingBurner& owner, float deltaTime, float targetDistance, float detectRange) const override {
        // 待機中だけ再使用待ちを減らし、対象が射程に入ったら詠唱へ進む。
        owner.cooldownTimer_ = (std::max)(0.0f, owner.cooldownTimer_ - deltaTime);
        owner.HideAttackTelegraph();

        // 標的が存在し、検知範囲に入っていて再使用待ちも終わった場合に充填を開始する。
        if (owner.GetTarget() && targetDistance <= detectRange && owner.cooldownTimer_ <= 0.0f) {
            owner.EnterState(State::kCharge, owner.GetChargeDuration());
        }
    }

    void ApplyVisualPose(const EnemyRingBurner& owner, engine::Vector3& scale, engine::Vector4&, float& emissive) const override {
        // 待機中は元の大きさを基準に弱い呼吸と発光だけを与える。
        const float breathe = std::sin(owner.idleTimer_ * 2.8f) * 0.025f;
        scale.x *= 1.0f + breathe;
        scale.y *= 1.0f - breathe * 0.45f;
        scale.z *= 1.0f + breathe;
        emissive = 1.35f + (breathe + 0.025f) * 8.0f;
    }
};

/// <summary>床の予兆と充填演出を進め、充填完了時に攻撃の輪を放つ。</summary>
class EnemyRingBurner::ChargeBehavior final : public StateBehavior {
  public:
    void Enter(EnemyRingBurner& owner) const override {
        // 前回の輪の半径を消し、予兆と充填演出を同じ開始時刻に揃える。
        owner.waveRadius_ = 0.0f;
        owner.SpawnChargeEffects();
        owner.TriggerAttackTelegraphCue({1.0f, 0.20f, 0.025f, 1.0f});
    }

    void Update(EnemyRingBurner& owner, float deltaTime, float, float) const override {
        // 充填の進行率で予兆半径を広げ、期限が来た時だけ輪を放出する。
        owner.stateTimer_ -= deltaTime;
        const float progress = 1.0f - (std::max)(0.0f, owner.stateTimer_) / owner.stateDuration_;
        const float pulseRadius = engine::Math::Lerp(1.05f, 1.72f, engine::Easing::OutQuint01(progress));
        owner.ShowAttackTelegraphCircle(owner.GetWorldPosition() + engine::Vector3{0.0f, 0.06f, 0.0f},
                                        pulseRadius * (std::max)(owner.baseScale_.x, owner.baseScale_.z), progress,
                                        {1.0f, 0.20f, 0.025f, 0.92f});
        // 充填中の火花の間隔が尽きた場合に、次の発生を試みる。
        if (owner.particleTimer_ <= 0.0f) {
            // GPU 粒子の管理を使用できる場合にだけ、台座上から火花を出す。
            if (auto* particles = engine::GpuParticleManager::GetInstance(); particles->IsInitialized()) {
                particles->Emit(kChargeParticle, owner.GetWorldPosition() +
                                                 engine::Vector3{0.0f, 1.12f * owner.baseScale_.y, 0.0f});
            }

            owner.particleTimer_ = 0.12f;
        }

        // 充填の残り時間が0になったら、輪を発生する段階へ移る。
        if (owner.stateTimer_ <= 0.0f) {
            owner.EnterState(State::kWave, owner.GetWaveDuration());
        }
    }

    void ApplyVisualPose(const EnemyRingBurner& owner, engine::Vector3& scale, engine::Vector4& color,
                         float& emissive) const override {
        // 発射前に押し潰しと発光を強め、床の予兆と本体の状態を一致させる。
        const float progress = 1.0f - (std::max)(0.0f, owner.stateTimer_) / owner.stateDuration_;
        const float pulse = std::sin(progress * kPi * 10.0f) * (0.03f + progress * 0.07f);
        scale.x *= 1.0f + pulse;
        scale.y *= 0.94f - progress * 0.10f;
        scale.z *= 1.0f + pulse;
        color = {1.0f, 0.54f + progress * 0.32f, 0.30f, 1.0f};
        emissive = 2.2f + progress * 4.8f;
    }

    void Exit(EnemyRingBurner& owner) const override {
        // 発射・踏まれて中断のどちらでも、床の予兆と充填メッシュを残さない。
        owner.HideAttackTelegraph();
        owner.StopAttackEffects();
    }
};

/// <summary>広がる攻撃の輪と当たり判定を同期し、終了後に硬直へ移る。</summary>
class EnemyRingBurner::WaveBehavior final : public StateBehavior {
  public:
    void Enter(EnemyRingBurner& owner) const override {
        // 輪の初期半径を表示アセットの開始半径に合わせ、初回フレームから判定を同期する。
        owner.waveDamageDone_ = false;
        owner.waveRadius_ = owner.GetWaveMaximumRadius() * kWaveStartRadiusRatio;
        owner.SpawnWaveEffects();
    }

    void Update(EnemyRingBurner& owner, float deltaTime, float, float) const override {
        owner.stateTimer_ -= deltaTime;
        const float progress = (std::clamp)(1.0f - owner.stateTimer_ / owner.stateDuration_, 0.0f, 1.0f);
        const float maximumRadius = owner.GetWaveMaximumRadius();
        const float previousRadius = owner.waveRadius_;

        // 発射直後に最大半径へ飛ばず、見た目と同じ等速で一周の輪を広げます。
        owner.waveRadius_ = engine::Math::Lerp(maximumRadius * kWaveStartRadiusRatio, maximumRadius, progress);
        owner.UpdateWaveDamage(previousRadius);

        // リングの最終半径まで判定を進めた後に残り時間を確認し、満了で硬直へ移る。
        if (owner.stateTimer_ <= 0.0f) {
            owner.EnterState(State::kRecovery, kRecoveryDuration);
        }
    }

    void ApplyVisualPose(const EnemyRingBurner& owner, engine::Vector3& scale, engine::Vector4& color,
                         float& emissive) const override {
        // 放出直後だけ反動を大きくし、輪の拡散とともに元の姿勢へ戻す。
        const float progress = 1.0f - (std::max)(0.0f, owner.stateTimer_) / owner.stateDuration_;
        const float recoil = std::exp(-progress * 8.0f);
        scale.x *= 1.0f + recoil * 0.13f;
        scale.y *= 0.84f + (1.0f - recoil) * 0.16f;
        scale.z *= 1.0f + recoil * 0.13f;
        color = {1.0f, 0.48f, 0.22f, 1.0f};
        emissive = 4.2f - progress * 2.2f;
    }

    void Exit(EnemyRingBurner& owner) const override {
        // 判定終了と同時に輪の表示スコープを回収する。
        owner.StopAttackEffects();
    }
};

/// <summary>放出後の硬直と姿勢を維持し、終了時に待機へ戻す。</summary>
class EnemyRingBurner::RecoveryBehavior final : public StateBehavior {
  public:
    void Update(EnemyRingBurner& owner, float deltaTime, float, float) const override {
        // 硬直後に待機へ戻し、その時点から次の充填までの間隔を数える。
        owner.stateTimer_ -= deltaTime;

        // 硬直の時間が尽きたら、通常の待機と再使用の時計を開始する。
        if (owner.stateTimer_ <= 0.0f) {
            owner.EnterState(State::kIdle, 0.01f);
            owner.cooldownTimer_ = owner.GetCooldownDuration();
        }
    }

    void ApplyVisualPose(const EnemyRingBurner&, engine::Vector3& scale, engine::Vector4&, float& emissive) const override {
        // 放出後の低い姿勢と弱い光を保ち、待機状態との差を出す。
        scale.y *= 0.94f;
        emissive = 1.05f;
    }
};

/// <summary>踏まれている間の攻撃と演出を止め、抑制が解けると硬直へ移る。</summary>
class EnemyRingBurner::SuppressedBehavior final : public StateBehavior {
  public:
    void Enter(EnemyRingBurner& owner) const override {
        // 上に乗られた間は攻撃を止め、予兆と輪の描画も消す。
        owner.HideAttackTelegraph();
        owner.StopAttackEffects();
    }

    void Update(EnemyRingBurner& owner, float deltaTime, float, float) const override {
        // 踏まれなくなって一定時間が経つと、硬直を経て再起動する。
        owner.stateTimer_ -= deltaTime;

        // 踏みつけによる抑制が切れたら、攻撃をすぐ始めず硬直へ移る。
        if (owner.stateTimer_ <= 0.0f) {
            owner.EnterState(State::kRecovery, kRecoveryDuration);
        }
    }

    void ApplyVisualPose(const EnemyRingBurner&, engine::Vector3& scale, engine::Vector4& color,
                         float& emissive) const override {
        // 停止状態は低い姿勢と寒色で攻撃不能と分かるようにする。
        scale.x *= 1.05f;
        scale.y *= 0.82f;
        scale.z *= 1.05f;
        color = {0.38f, 0.92f, 1.0f, 1.0f};
        emissive = 0.72f;
    }
};

const EnemyRingBurner::StateBehavior& EnemyRingBurner::BehaviorFor(State state) {
    // Replayへ保存したStateの番号と配列順を合わせ、各状態の処理を選ぶ。
    static const IdleBehavior kIdle;
    static const ChargeBehavior kCharge;
    static const WaveBehavior kWave;
    static const RecoveryBehavior kRecovery;
    static const SuppressedBehavior kSuppressed;
    static const std::array<const StateBehavior*, 5> sBehaviors = {
        &kIdle, &kCharge, &kWave, &kRecovery, &kSuppressed};
    return *sBehaviors[static_cast<std::size_t>(state)];
}

// 砲台の基礎モデルと配置ごとの調整項目を登録し、上面を足場にも使える判定にする。
void EnemyRingBurner::Initialize(engine::Object3DCommon* common, const std::string& modelName) {
    BaseEnemy::Initialize(common, modelName);
    SetName("Enemy_RingBurner");
    SetEnemyType("RingBurner");

    // 配置固有の攻撃設定はクラス側で公開し、従来のparamをそのまま読み書きする。
    // 登録処理は現在の個体値を変更せず、二個目以降の同型登録は共通側で省く。
    engine::ObjectPropertyDefinition<EnemyRingBurner> properties(*this, "RingBurner", "リングバーナー（配置ごとの攻撃）");
    using Parameter = engine::Object3D::EntityParameter;
    properties.Parameter("最大半径", "moveAmount", &Parameter::moveAmount, 6.0f, 48.0f,
        nullptr, {}, {.speed = 0.25f});
    // 倍率だけは旧UIと同じ上下限をSetterでも守り、直接入力でも範囲外にしない。
    properties.Accessor<float>("リング拡大速度 (倍率)", "ringWaveSpeed", "param.ringWaveSpeed",
        [](const EnemyRingBurner& object) {
            return object.GetParameters() ? object.GetParameters()->ringWaveSpeed : Parameter{}.ringWaveSpeed;
        },
        [](EnemyRingBurner& object, const float& value) {
            // パラメーターが未生成なら、速度の倍率を反映する前に既定値を作る。
            if (!object.GetParameters()) object.ResetParameters();
            object.SetParameter(&Parameter::ringWaveSpeed, (std::clamp)(value, 0.25f, 4.0f));
        }, 0.25f, 4.0f, nullptr, {},
        {.speed = 0.05f, .format = "%.2f x",
         .help = +[](const EnemyRingBurner& object) -> std::string {
             return std::format("最大半径への到達: {:.2f} 秒\n"
                 "リングは等速に拡大します。頭に乗ると停止し、降りた後も4秒間停止します。"
                 "感知範囲は「この種類の基本ステータスを調整」から変更できます。", object.GetWaveDuration());
         }});
    properties.Parameter("攻撃の待機時間", "interval", &Parameter::interval, 1.2f, 8.0f);
    properties.Parameter("発射前の予告時間", "shakeDuration", &Parameter::shakeDuration, 0.45f, 1.4f);

    SetStatic(false);
    SetMaterialType(engine::MaterialType::kStandard);
    SetMetallic(0.72f);
    SetRoughness(0.24f);
    SetColor({1.0f, 1.0f, 1.0f, 1.0f});
    SetEmissive(1.35f);
    SetDefaultColor(GetColor());

    // groundを併記し、上面だけは安全な足場として押し戻せるようにします。
    SetCollisionAttribute(engine::collisionCategories::Get("enemy") | engine::collisionCategories::Get("ground"));
    SetCollisionMask(engine::collisionCategories::Get("player") | engine::collisionCategories::Get("player_attack") | engine::collisionCategories::Get("player_bullet"));
    SetColliderType(engine::ColliderType::kObb);
    SetCollisionSize({1.25f, kModelHeight * 0.5f, 1.25f});
    engine::ColliderConfig collider = GetColliderConfig();
    collider.center = {0.0f, kModelHeight * 0.5f, 0.0f};
    SetColliderConfig(collider);

    baseScale_ = GetScale();
    hasBaseScale_ = true;
    cooldownTimer_ = 0.18f;
}

void EnemyRingBurner::Update(float deltaTime) {
    // 上面にプレイヤーがいる間は攻撃状態より抑止状態を優先する。
    ResolveRuntimeTarget();

    // 固有AIを更新できない状態を共通処理で進めた場合は、そのフレームの輪や姿勢を評価しない。
    if (UpdateInactiveState(deltaTime)) {
        return;
    }

    // 演出の変形と粒子の時計を進めます。砲台として動作するため、通常の追跡速度は与えません。
    EnsureBaseScale();
    idleTimer_ += deltaTime;
    particleTimer_ = (std::max)(0.0f, particleTimer_ - deltaTime);
    SetVelocity({0.0f, 0.0f, 0.0f});

    // 踏まれている間は抑制タイマーを更新し続け、降りてから初めて残り時間を減らします。
    if (IsTargetStandingOnTop()) {
        // 踏まれていない状態から初めて踏まれた更新でのみ、抑制への入場処理で演出を止める。
        if (state_ != State::kSuppressed) {
            EnterState(State::kSuppressed, kSuppressedReleaseDuration);
        }

        stateTimer_ = kSuppressedReleaseDuration;
        cooldownTimer_ = GetCooldownDuration() * 0.38f;
    // 上面の条件を満たさない間は、抑制の残り時間も含めて現在の状態を進める。
    } else {
        UpdateCombat(deltaTime);
    }

    UpdateVisualPose(deltaTime);
    BaseEnemy::Update(deltaTime);
}

void EnemyRingBurner::ResolveRuntimeTarget() {
    // 編集・再生で対象が未接続でも、現在シーンのプレイヤーを後から結び付ける。
    if (GetTarget()) {
        return;
    }

    engine::SceneManager* sceneManager = engine::SceneManager::GetInstance();
    engine::BaseScene* scene = sceneManager ? sceneManager->GetCurrentScene() : nullptr;

    // 現在のシーンを取得できる場合だけ、そこに登録されたプレイヤーを標的にする。
    if (scene) {
        RestoreAITarget(GetScenePlayer(scene));
    }
}

bool EnemyRingBurner::UpdateInactiveState(float deltaTime) {
    // 休眠や撃破中は固有AIを動かさず、共通更新だけで退場を進める。
    if (IsDormant() || ShouldHandleDefeatEffect()) {
        HideAttackTelegraph();
        StopAttackEffects();
        BaseEnemy::Update(deltaTime);
        return true;
    }

    return false;
}

void EnemyRingBurner::EnsureBaseScale() {
    // 外部からスケールを指定された個体では、その値を以後の姿勢補間の基準にする。
    if (!hasBaseScale_) {
        baseScale_ = GetScale();
        hasBaseScale_ = true;
    }
}

void EnemyRingBurner::EnterState(State state, float duration) {
    // 旧状態の演出を片付けてから新状態を開始し、秒数0での進行率除算を防ぐ。
    BehaviorFor(state_).Exit(*this);
    state_ = state;
    stateDuration_ = (std::max)(duration, 0.001f);
    stateTimer_ = stateDuration_;

    // 輪以外の状態に移る場合は、前回の命中済み状態を消す。輪へ入る場合は入場側で消す。
    if (state != State::kWave) {
        waveDamageDone_ = false;
    }

    BehaviorFor(state_).Enter(*this);
}

void EnemyRingBurner::UpdateCombat(float deltaTime) {
    // JSONの検知距離を安全範囲へ収めてから、現在状態の振る舞いへ渡す。
    const float targetDistance = GetPlanarTargetDistance();
    const float configuredRange = GetParameters().has_value() ? GetParameters()->detectionRange : GetDetectionRange();
    const float detectRange = (std::clamp)(configuredRange, 8.0f, 80.0f);
    BehaviorFor(state_).Update(*this, deltaTime, targetDistance, detectRange);
}

void EnemyRingBurner::UpdateWaveDamage(float previousRadius) {
    // 一度被弾を通知した輪は、その後のフレームでは同じ対象を調べません。
    if (waveDamageDone_ || !GetTarget()) {
        return;
    }

    const engine::Vector3 origin = GetWorldPosition();
    const engine::Vector3 targetPosition = GetTarget()->GetWorldPosition();
    const float targetDistance = PlanarDistance(origin, targetPosition);
    const float targetRelativeHeight = targetPosition.y - origin.y;
    const float horizontalScale = (std::max)(baseScale_.x, baseScale_.z);
    // 帯の片側の幅は本体の大きさから決めます。輪が広がるときは現在半径の4.5%も下限として使います。
    const float bandWidth = (std::max)(kWaveBandHalfWidth * horizontalScale, waveRadius_ * 0.045f);

    // フレーム間に通過した帯も調べ、処理落ちで輪がプレイヤーを飛び越えないようにします。
    const bool crossesRing = targetDistance >= previousRadius - bandWidth && targetDistance <= waveRadius_ + bandWidth;

    // 下段の救済床には届かせず、同じ高さのプレイヤーだけを対象にします。
    const bool isLowEnough =
        targetRelativeHeight >= -0.65f * baseScale_.y && targetRelativeHeight <= kWaveJumpClearHeight * baseScale_.y;
    // フレーム間で輪の帯が通過し、標的も上下の許容範囲にいた場合だけ命中候補とする。
    if (!crossesRing || !isLowEnough) {
        return;
    }

    // 水平には輪の中心から外向き、鉛直には上向きの速度を渡します。
    const engine::Vector3 knockbackDirection = NormalizePlanar(targetPosition - origin);
    DamageEvent damageEvent;
    damageEvent.target = GetTarget();
    damageEvent.attacker = this;
    damageEvent.damageAmount = kWaveDamage;
    damageEvent.damageType = DamageType::kFire;
    damageEvent.knockbackVelocity = {knockbackDirection.x * 13.0f, 6.0f, knockbackDirection.z * 13.0f};
    EventManager::GetInstance()->Dispatch(damageEvent);
    HitEffectDirector::SpawnEnemyAbilityHit(targetPosition + engine::Vector3{0.0f, 0.55f, 0.0f});
    waveDamageDone_ = true;
}

void EnemyRingBurner::UpdateVisualPose(float deltaTime) {
    // 各状態が決める目標姿勢を基準スケールから作り、急な切替を補間する。
    engine::Vector3 targetScale = baseScale_;
    engine::Vector4 targetColor = GetDefaultColor();
    float emissive = 1.35f;

    BehaviorFor(state_).ApplyVisualPose(*this, targetScale, targetColor, emissive);

    engine::Vector3 currentScale = GetScale();
    currentScale = engine::Math::Lerp(currentScale, targetScale, (std::min)(1.0f, deltaTime * 12.0f));
    SetScale(currentScale);
    SetColor(targetColor);
    SetEmissive(emissive);
}

bool EnemyRingBurner::IsTargetStandingOnTop() const {
    // 輪の回避を兼ねた踏みつけを、接地・水平距離・上面との高さで判定する。
    const Player* player = dynamic_cast<const Player*>(GetTarget());

    // 標的がプレイヤーで、かつ接地している場合にだけ、砲台の上にいるか位置を調べる。
    if (!player || !player->IsGrounded()) {
        return false;
    }

    const engine::Vector3 origin = GetWorldPosition();
    const engine::Vector3 targetPosition = player->GetWorldPosition();
    const float horizontalScale = (std::max)(baseScale_.x, baseScale_.z);
    const float distance = PlanarDistance(origin, targetPosition);
    const float relativeHeight = targetPosition.y - origin.y;
    return distance <= kTopRadius * horizontalScale && relativeHeight >= kModelHeight * baseScale_.y * 0.62f &&
           relativeHeight <= kModelHeight * baseScale_.y + 2.4f;
}

float EnemyRingBurner::GetPlanarTargetDistance() const {
    // 対象がない間は射程外として扱い、不意に充填状態へ入らない。
    return GetTarget() ? PlanarDistance(GetWorldPosition(), GetTarget()->GetWorldPosition()) : 99999.0f;
}

float EnemyRingBurner::GetChargeDuration() const {
    // 既存の揺れ時間を充填時間へ流用し、極端な設定値は制限する。
    return GetParameters().has_value() ? (std::clamp)(GetParameters()->shakeDuration, 0.45f, 1.40f) : 0.78f;
}

float EnemyRingBurner::GetCooldownDuration() const {
    // 敵の行動間隔を再使用待ちへ流用し、連射や長時間停止を避ける。
    return GetParameters().has_value() ? (std::clamp)(GetParameters()->interval, 1.2f, 8.0f) : 3.0f;
}

float EnemyRingBurner::GetWaveMaximumRadius() const {
    // 設定した移動量を輪の到達距離とし、配置スケールにも追従させる。
    const float horizontalScale = (std::max)(baseScale_.x, baseScale_.z);
    const float configured = GetParameters().has_value() ? GetParameters()->moveAmount : 11.0f;
    return (std::clamp)(configured, 6.0f, 48.0f) * horizontalScale;
}

float EnemyRingBurner::GetWaveDuration() const {
    // 速度を上げた分だけ到達時間を短縮し、判定と表示を同じ進行率に保つ。
    const float speed = GetParameters().has_value() ? (std::clamp)(GetParameters()->ringWaveSpeed, 0.25f, 4.0f) : 1.0f;
    return kWaveDuration / speed;
}

void EnemyRingBurner::SpawnChargeEffects() {
    // 充填のメッシュ演出と火花を本体の高さ・大きさに合わせて置く。
    const engine::Vector3 origin = GetWorldPosition() + engine::Vector3{0.0f, 0.18f * baseScale_.y, 0.0f};
    const float scale = (std::max)(baseScale_.x, baseScale_.z);

    // 個体ごとの充填期限まで表示し、状態を離れる時は専用スコープで即座に回収する。
    if (auto* meshEffects = engine::MeshEffectManager::GetInstance()) {
        StopAttackEffects();
        attackEffectScope_ = meshEffects->CreateEffectScope();
        meshEffects->SpawnEffectAtScoped(attackEffectScope_, kChargeEffect, origin, {},
                                        {scale, baseScale_.y, scale}, stateDuration_);
    }

    // GPU 粒子が初期化済みなら、メッシュとは独立に上部の火花を一度出す。
    if (auto* particles = engine::GpuParticleManager::GetInstance(); particles->IsInitialized()) {
        particles->Emit(kChargeParticle, origin + engine::Vector3{0.0f, 1.12f * baseScale_.y, 0.0f});
    }
}

void EnemyRingBurner::SpawnWaveEffects() {
    // 作成時の半径11を基準に表示を拡縮し、判定の最大半径と揃える。
    const engine::Vector3 origin = GetWorldPosition() + engine::Vector3{0.0f, 0.34f * baseScale_.y, 0.0f};
    const float authoredRadius = 11.0f;
    const float maximumRadius = GetWaveMaximumRadius();
    const float effectScale = maximumRadius / authoredRadius;

    // 前の演出を止め、放出の光と攻撃の輪を同じスコープで管理する。
    if (auto* meshEffects = engine::MeshEffectManager::GetInstance()) {
        StopAttackEffects();
        attackEffectScope_ = meshEffects->CreateEffectScope();
        const engine::Vector3 scale = {effectScale, baseScale_.y * 3.0f, effectScale};
        const float waveDuration = GetWaveDuration();
        // 芝の先端より高い位置に発光縁を置き、足元の輪と同じ半径で進める。
        const auto rimOrigin = origin + engine::Vector3{0.0f, 0.78f * baseScale_.y, 0.0f};

        // 本体上部の縁から光を外へ走らせ、消える時点の攻撃半径に合流させる。
        // 見せ方だけを補い、進行中の攻撃判定には触れない。
        const float launchStartRadius = kTopRadius * (std::max)(baseScale_.x, baseScale_.z);
        const float launchEndRadius = engine::Math::Lerp(
            waveRadius_, maximumRadius, (std::min)(1.0f, kWaveLaunchDuration / waveDuration));
        const size_t firstLaunchEffect = meshEffects->GetActiveEffects().size();
        meshEffects->SpawnEffectAtScoped(attackEffectScope_, kWaveLaunchEffect, rimOrigin, {},
                                        {launchStartRadius, baseScale_.y, launchStartRadius}, kWaveLaunchDuration);
        const auto& effects = meshEffects->GetActiveEffects();
        for (size_t index = firstLaunchEffect; index < effects.size(); ++index) {
            auto& launch = *effects[index];
            launch.SetEndScale({launchEndRadius, baseScale_.y, launchEndRadius});
        }

        meshEffects->SpawnEffectAtScoped(attackEffectScope_, kWaveHeatEffect, rimOrigin, {}, scale, waveDuration);
        meshEffects->SpawnEffectAtScoped(attackEffectScope_, kWaveEffect, origin, {0.0f, 0.0f, 0.0f}, scale, waveDuration);
    }

    // GPU 粒子が初期化済みなら、輪を放出した時点の火の粉を追加する。
    if (auto* particles = engine::GpuParticleManager::GetInstance(); particles->IsInitialized()) {
        particles->Emit(kFireParticle, origin + engine::Vector3{0.0f, 1.05f * baseScale_.y, 0.0f});
    }
}

void EnemyRingBurner::StopAttackEffects() {
    // 踏まれて中断した場合も、現在の状態が所有する予告または波を回収する。
    // 専用スコープが確保されていた場合だけ停止し、同じ演出を次の状態から止め直さない。
    if (attackEffectScope_ != 0) {
        engine::MeshEffectManager::GetInstance()->StopEffectScope(attackEffectScope_);
        attackEffectScope_ = 0;
    }
}

std::unique_ptr<engine::Object3D> EnemyRingBurner::Clone() const {
    // シーン配置を複製するときも固有AIを新規生成し、対象と調整済みスケールを引き継ぐ。
    auto clone = std::make_unique<EnemyRingBurner>();
    assert(GetObjectCommon() != nullptr);
    clone->Initialize(GetObjectCommon(), GetModelName());
    clone->CopyFrom(this);
    clone->SetTarget(GetTarget());
    clone->SetDetectionRange(GetDetectionRange());
    clone->baseScale_ = baseScale_;
    clone->hasBaseScale_ = true;
    return clone;
}

void EnemyRingBurner::SetCarried(bool isCarried) {
    // 固定砲台は吸収・持ち運びの対象外です。
    (void)isCarried;
}

void EnemyRingBurner::ApplyManagedScale(const engine::Vector3& scale) {
    // エディターで指定した大きさを、輪の半径と姿勢補間の基準にも反映する。
    baseScale_ = scale;
    hasBaseScale_ = true;
    SetScale(scale);
}

void EnemyRingBurner::CaptureReplayCustomState(json& state) const {
    // 輪の半径と被弾済み状態も保存し、巻き戻し時の二重ダメージを避ける。
    BaseEnemy::CaptureReplayCustomState(state);
    state["ringBurnerState"] = static_cast<std::int32_t>(state_);
    state["ringBurnerStateTimer"] = stateTimer_;
    state["ringBurnerStateDuration"] = stateDuration_;
    state["ringBurnerCooldown"] = cooldownTimer_;
    state["ringBurnerWaveRadius"] = waveRadius_;
    state["ringBurnerIdleTimer"] = idleTimer_;
    state["ringBurnerWaveDamageDone"] = waveDamageDone_;
}

void EnemyRingBurner::RestoreReplayCustomState(const json& state) {
    // 保存番号を有効な状態範囲へ収め、欠損した録画は待機値で復元する。
    BaseEnemy::RestoreReplayCustomState(state);
    state_ = static_cast<State>((std::clamp)(state.value("ringBurnerState", 0), 0, 4));
    stateTimer_ = state.value("ringBurnerStateTimer", 0.0f);
    stateDuration_ = state.value("ringBurnerStateDuration", 0.0f);
    cooldownTimer_ = state.value("ringBurnerCooldown", 0.0f);
    waveRadius_ = state.value("ringBurnerWaveRadius", 0.0f);
    idleTimer_ = state.value("ringBurnerIdleTimer", 0.0f);
    waveDamageDone_ = state.value("ringBurnerWaveDamageDone", false);
}
