#include "game/actor/enemy/boss/false_king/EnemyFalseKingSlime.Internal.h"

#include "game/actor/enemy/boss/false_king/attacks/FalseKingAttacks.h"

using namespace enemyFalseKingSlimeImplementation;

void FalseKingRoyalShockwave::BeginWindup(const EnemyAttackDefinition&) {
    // 白い柔らかな輪は攻撃判定ではなく、外から中心へ力が集まる充填層に限定します。
    shockwaveChargeVisual_ = boss_.CreateRoyalVisual("FalseKing_ShockwaveCharge", "Primitives/cylinder",
                                               engine::MaterialType::kShockwave, {1.0f, 0.92f, 0.76f, 0.0f}, 1.65f);
    // 充填層を作成できたら最初は隠す。描画データもある場合のみ収束の周期と強さを設定する。
    if (shockwaveChargeVisual_) {
        shockwaveChargeVisual_->SetIsVisible(false);


        // 描画パラメーターにアクセスできるときにだけ、輪の収束に使う周期と強さを設定する。
        if (engine::MeshRenderer* renderer = shockwaveChargeVisual_->GetMeshRenderer()) {
            if (engine::MeshRenderer::WaterParamForGpu* charge = renderer->GetWaterParamData()) {
                charge->waveSpeed = 0.82f;
                charge->waveFrequency = 3.2f;
                charge->effectType = 3.0f;
                charge->effectScale = 0.92f;
                charge->effectSoftness = 0.22f;
                charge->effectIntensity = 1.88f;
            }
        }

        shockwaveChargeVisual_->UpdateWorldMatrix(true);
    }
}

// ボス直下に収束する輪と内向きの粒子を描き、着地後の衝撃波と見た目を分ける。
void FalseKingRoyalShockwave::UpdateWindup(float deltaTime, const EnemyAttackDefinition&, float progress, const engine::Vector4&) {
    // 溜めはボス直下の一層だけに絞り、着地後の攻撃リングと混同させません。
    const engine::Vector3 chargeCenter = boss_.FindGroundPoint(boss_.GetTranslate()) + engine::Vector3{0.0f, 0.06f, 0.0f};
    const float contraction = SmoothStep01(progress);
    const float pulse = 1.0f + std::sin(progress * kPi * 8.0f) * 0.06f * progress;

    // 収束輪が生成済みなら、予兆の進み具合で地面の半径・透明度・回転を更新する。
    if (shockwaveChargeVisual_) {
        const float radius = engine::Math::Lerp(5.8f, 2.75f, contraction) * pulse;
        shockwaveChargeVisual_->SetIsVisible(progress > 0.02f);
        shockwaveChargeVisual_->SetTranslate(chargeCenter);
        shockwaveChargeVisual_->SetScale({radius, 0.045f + progress * 0.035f, radius});
        shockwaveChargeVisual_->SetRotationY(-boss_.idleTimer_ * (0.45f + progress * 1.35f));
        shockwaveChargeVisual_->SetColor(
            {1.0f, boss_.battlePhase_ >= 3 ? 0.78f : 0.94f, boss_.battlePhase_ >= 3 ? 1.0f : 0.78f, 0.34f + progress * 0.46f});
        shockwaveChargeVisual_->Update(deltaTime);
        shockwaveChargeVisual_->UpdateWorldMatrix(true);
    }

    // 間隔を過ぎたときだけ輪の上から内向きに粒子を出す。特殊材質を省くプレビューにも予兆を残す。
    if (boss_.effectTimer_ <= 0.0f) {
        constexpr std::int32_t kChargePointCount = 12;
        const float chargeRadius = engine::Math::Lerp(5.8f, 2.75f, contraction) * pulse;
        const float rotationOffset = boss_.idleTimer_ * (0.55f + progress * 0.65f);

        for (std::int32_t pointIndex = 0; pointIndex < kChargePointCount; ++pointIndex) {
            const float angle =
                rotationOffset + static_cast<float>(pointIndex) * kTwoPi / static_cast<float>(kChargePointCount);
            const engine::Vector3 radial{std::sin(angle), 0.0f, std::cos(angle)};
            const engine::Vector3 particlePosition = chargeCenter + radial * chargeRadius + engine::Vector3{0.0f, 0.14f, 0.0f};
            boss_.EmitDirectedPreset(kShockwaveChargeRingPreset, particlePosition,
                               {-radial.x, 0.16f + progress * 0.10f, -radial.z}, 0.46f + progress * 0.38f);
        }

        boss_.effectTimer_ += 0.13f;
    }
}

void FalseKingRoyalShockwave::BeginActive() {
    // 着地点を開始時に固定し、ジャンプ後に出す波の予告位置と揃えます。
    const EnemyAttackDefinition& attack = boss_.GetAttackDefinition(kRoyalShockwaveAttackId);
    // 地面上の始点から狙いへ移動します。距離は攻撃設定由来の上限を超えないようにします。
    boss_.attackStartPosition_ = boss_.FindGroundPoint(boss_.GetTranslate());
    engine::Vector3 toTarget = boss_.lockedTargetPosition_ - boss_.attackStartPosition_;
    toTarget.y = 0.0f;
    const float targetDistance = engine::Math::Length(toTarget);
    boss_.lockedDirection_ = targetDistance > 0.001f ? toTarget / targetDistance : boss_.lockedDirection_;
    const float maximumTravel = std::clamp(attack.recommendedTargetDistance, 6.0f, 14.0f);
    const float travelDistance = (std::min)(targetDistance, maximumTravel);
    boss_.attackEndPosition_ = boss_.FindGroundPoint(boss_.attackStartPosition_ + boss_.lockedDirection_ * travelDistance);

    // ジャンプ時間と高さを決め、着地フラグと溜め用の表示を初期化します。
    shockwaveJumpTimer_ = 0.0f;
    shockwaveJumpDuration_ = std::clamp(attack.activeDuration * 0.31f, 0.74f, 1.05f);
    shockwaveJumpHeight_ = 5.6f + static_cast<float>(boss_.battlePhase_) * 0.85f;
    shockwaveLanded_ = false;
    shockwaveChargeVisual_.reset();
    // 通常の接地・速度を解除して、次の更新から演出用の軌道で動かします。
    boss_.SetGrounded(false);
    boss_.SetVelocity({});
    boss_.EmitDirectedPreset(kShockwaveDustPreset, boss_.attackStartPosition_, {0.0f, 1.0f, 0.0f}, 0.58f);
}

void FalseKingRoyalShockwave::UpdateActive(float deltaTime, const engine::Vector3&, engine::Vector3& velocity) {
    // 始点と終点を滑らかに補間し、弧の高さだけを正弦波で加えます。
    velocity = {};

    // 着地後は時間だけ進め、飛行時の位置更新と着地処理を繰り返しません。
    if (shockwaveLanded_) {
        shockwaveJumpTimer_ += deltaTime;
        boss_.HideAttackTelegraph();
        return;
    }

    // 離陸から着地までの進行率でワールド位置を上書きし、通常移動をこのフレームは抑えます。
    shockwaveJumpTimer_ += deltaTime;
    const float progress = std::clamp(shockwaveJumpTimer_ / (std::max)(shockwaveJumpDuration_, 0.01f), 0.0f, 1.0f);
    engine::Vector3 position = LerpVector3(boss_.attackStartPosition_, boss_.attackEndPosition_, SmoothStep01(progress));
    // sinに0〜πを渡すと、始点と終点の加算は0、進行率0.5ではジャンプ高さを全量加えます。
    position.y += std::sin(progress * kPi) * shockwaveJumpHeight_;
    boss_.SetTranslate(position);
    // ここで移動先を確定したので、同じフレームに通常の移動で位置を上書きしないようにします。
    boss_.scriptedMovementThisFrame_ = true;
    boss_.SetGrounded(false);
    boss_.UpdateFacing(boss_.lockedDirection_, 0.34f);

    // 地面の円で、空中のボスの下ではなく実際の着地点を示します。
    const EnemyAttackDefinition& attack = boss_.GetAttackDefinition(kRoyalShockwaveAttackId);
    boss_.ShowAttackTelegraphCircle(boss_.attackEndPosition_, (std::max)(2.8f, attack.radius * 3.4f), SmoothStep01(progress),
                              boss_.battlePhase_ >= 3 ? engine::Vector4{0.90f, 0.18f, 1.0f, 0.78f}
                                                : engine::Vector4{1.0f, 0.62f, 0.10f, 0.78f});

    // 離陸直後と着地直前を除いた飛行区間だけ、後方へ粒子を出します。
    boss_.effectTimer_ -= deltaTime;

    if (boss_.effectTimer_ <= 0.0f && progress > 0.10f && progress < 0.92f) {
        boss_.EmitDirectedPreset(kChargePreset, position + engine::Vector3{0.0f, boss_.baseScale_.y * 0.72f, 0.0f},
                           {-boss_.lockedDirection_.x, 0.16f, -boss_.lockedDirection_.z}, 0.78f + progress * 0.44f);
        boss_.effectTimer_ += 0.12f;
    }

    // 軌道の終端で着地処理に渡し、波と着弾判定を起動します。
    if (progress >= 1.0f) {
        FinishShockwaveLanding();
    }
}

void FalseKingRoyalShockwave::FinishShockwaveLanding() {
    // 着地後に波を生成し、ジャンプの着弾判定を重複させません。
    if (shockwaveLanded_) {
        return;
    }
    // 終点で接地状態を確定し、空中の速度と着地点の予兆を片付けます。
    shockwaveLanded_ = true;
    boss_.SetTranslate(boss_.attackEndPosition_);
    boss_.scriptedMovementThisFrame_ = true;
    boss_.SetGrounded(true);
    boss_.SetVelocity({});
    boss_.HideAttackTelegraph();

    // 地面の着弾位置を基準に封印破壊を試し、拡大する波と即時の着地エフェクトを出します。
    const engine::Vector3 impactPosition = boss_.FindGroundPoint(boss_.attackEndPosition_);
    boss_.TryBreakCrownSeal(impactPosition, 1);
    boss_.SpawnRoyalWaves();
    boss_.EmitDirectedPreset(kShockwavePreset, impactPosition, {0.0f, 1.0f, 0.0f}, 1.72f);
    boss_.EmitDirectedPreset(kShockwaveDustPreset, impactPosition, {0.0f, 1.0f, 0.0f}, 1.32f);

    // 着地直後の近距離判定を行います。後から広がる波の判定は UpdateRoyalWaves() が担当します。
    const EnemyAttackDefinition& attack = boss_.GetAttackDefinition(kRoyalShockwaveAttackId);
    boss_.DamageTargetAt(impactPosition, (std::max)(2.7f, attack.radius * 3.1f), 3.2f, attack.damage, DamageType::kExplosion,
                   {boss_.lockedDirection_.x * 6.5f, 7.2f, boss_.lockedDirection_.z * 6.5f});

    // カメラを取得できる場合は、着地の衝撃を短い画面揺れで伝えます。
    if (engine::Camera* camera = engine::CameraManager::GetInstance()->GetMainCamera()) {
        camera->StartShake(0.24f, boss_.battlePhase_ >= 3 ? 0.085f : 0.065f, 27.0f, {0.58f, 0.38f, 0.20f});
    }
}
