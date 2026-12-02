#include "game/actor/enemy/boss/false_king/EnemyFalseKingSlime.Internal.h"

#include "game/actor/enemy/boss/false_king/attacks/FalseKingAttacks.h"

using namespace enemyFalseKingSlimeImplementation;

// 本体の足元から、突進の最大射程と命中幅に合う線を出す。
void FalseKingKingRush::UpdateWindup(float, const EnemyAttackDefinition& attack, float progress, const engine::Vector4& warningColor) {
    boss_.ShowAttackTelegraphLine(boss_.FindGroundPoint(boss_.GetTranslate()), boss_.lockedDirection_,
                            (std::min)(attack.maxRange, 13.0f + static_cast<float>(boss_.battlePhase_) * 2.6f),
                            attack.radius * 2.0f, progress, warningColor);
}

void FalseKingKingRush::BeginActive() {
    // 連続突進の一段目を準備し、突進中だけ使う翼の見た目を作ります。
    rushStep_ = 0;
    rushWingsVisual_ = boss_.CreateRoyalMesh("FalseKing_RushWings", kRushWingsModel, {1.0f, 1.0f, 1.0f, 1.0f},
                                       boss_.battlePhase_ >= 3 ? 2.0f : 1.7f);
    // 翼は予兆の進行に合わせて表示するため、生成直後は隠します。
    if (rushWingsVisual_) {
        rushWingsVisual_->SetIsVisible(false);
        rushWingsVisual_->UpdateWorldMatrix(true);
    }

    // 一段目の開始位置と予告線は、後続の突進と同じ入口で準備します。
    BeginRushStep(rushStep_);
}

void FalseKingKingRush::BeginRushStep(std::int32_t step) {
    // 各段の開始時に狙いを固定し、予告線と実際の移動終点を揃えます。
    const EnemyAttackDefinition& attack = boss_.GetAttackDefinition(kKingRushAttackId);
    boss_.attackStartPosition_ = boss_.FindGroundPoint(boss_.GetTranslate());

    // 対象がいる場合だけ、現在の対象位置を使ってこの段の初期方向を決めます。
    if (boss_.GetTarget()) {
        boss_.lockedTargetPosition_ = boss_.FindGroundPoint(boss_.GetTarget()->GetWorldPosition());
        boss_.lockedDirection_ = NormalizePlanar(boss_.lockedTargetPosition_ - boss_.attackStartPosition_);
    }

    // 攻撃設定の最大射程を上限として終点を置き、段ごとの時間と命中履歴をリセットします。
    const float distance = (std::min)(attack.maxRange, 13.0f + static_cast<float>(boss_.battlePhase_) * 2.6f);
    boss_.attackEndPosition_ = boss_.FindGroundPoint(boss_.attackStartPosition_ + boss_.lockedDirection_ * distance);
    rushStepTimer_ = 0.0f;
    rushStepDuration_ = boss_.battlePhase_ >= 3 ? 0.70f : 0.82f;
    rushDamageApplied_ = false;
    // この時点の進行方向と移動距離を予告線に渡します。溜め中の追従は UpdateActive() が担当します。
    boss_.ShowAttackTelegraphLine(boss_.attackStartPosition_, boss_.lockedDirection_, distance, attack.radius * 2.0f, 0.85f,
                            boss_.battlePhase_ >= 3 ? engine::Vector4{0.88f, 0.18f, 1.0f, 0.82f}
                                              : engine::Vector4{1.0f, 0.64f, 0.10f, 0.82f});
    (void)step;
}

void FalseKingKingRush::UpdateActive(float deltaTime, const engine::Vector3& targetDirection, engine::Vector3& velocity) {
    // 固定した突進路を進み、各段で一度だけ接触ダメージを与えます。
    const EnemyAttackDefinition& attack = boss_.GetAttackDefinition(kKingRushAttackId);
    const std::int32_t rushCount = boss_.battlePhase_ == 1 ? 2 : 3;

    // 全段が終わったら、速度と予告線・翼を片付けて突進処理を抜けます。
    if (rushStep_ >= rushCount) {
        velocity = {0.0f, 0.0f, 0.0f};
        boss_.HideAttackTelegraph();

        // 翼を作成済みの場合は、全段が終わった時点で隠す。
        if (rushWingsVisual_) {
            rushWingsVisual_->SetIsVisible(false);
        }

        return;
    }

    rushStepTimer_ += deltaTime;
    const float progress = std::clamp(rushStepTimer_ / (std::max)(rushStepDuration_, 0.01f), 0.0f, 1.0f);
    // 一段の時間を0〜1で表し、最初の22%を溜め、残る78%を実際の移動に使います。
    const float chargeEnd = 0.22f;

    // 溜め中はその場で対象の方向を追い、終点と予告線を揃え続けます。
    if (progress < chargeEnd) {
        velocity = {0.0f, 0.0f, 0.0f};
        boss_.lockedDirection_ = NormalizePlanar(targetDirection);
        const float distance = (std::min)(attack.maxRange, 13.0f + static_cast<float>(boss_.battlePhase_) * 2.6f);
        boss_.attackEndPosition_ = boss_.FindGroundPoint(boss_.attackStartPosition_ + boss_.lockedDirection_ * distance);
        boss_.UpdateFacing(boss_.lockedDirection_, 0.26f);
        const float telegraphProgress = SmoothStep01(progress / chargeEnd);
        boss_.ShowAttackTelegraphLine(boss_.attackStartPosition_, boss_.lockedDirection_, distance, attack.radius * 2.0f,
                                telegraphProgress,
                                {1.0f, boss_.battlePhase_ >= 3 ? 0.18f : 0.60f, boss_.battlePhase_ >= 3 ? 1.0f : 0.08f, 0.82f});
        // 溜めが進むにつれて翼を表示し、突進開始地点で広げます。
        if (rushWingsVisual_) {
            const float yaw = std::atan2(boss_.lockedDirection_.x, boss_.lockedDirection_.z);
            const float spread = 0.55f + telegraphProgress * 0.55f;
            rushWingsVisual_->SetIsVisible(telegraphProgress > 0.08f);
            rushWingsVisual_->SetTranslate(boss_.attackStartPosition_ + engine::Vector3{0.0f, 0.78f, 0.0f});
            rushWingsVisual_->SetRotationY(yaw);
            rushWingsVisual_->SetScale({spread, 0.82f + telegraphProgress * 0.18f, spread});
            rushWingsVisual_->Update(deltaTime);
            rushWingsVisual_->UpdateWorldMatrix(true);
        }

        return;
    }

    // 溜めが終わったら方向を固定し、位置補間で移動します。このフレームの速度による移動は抑えます。
    boss_.HideAttackTelegraph();
    // 残り78%を0〜1に引き伸ばすため、溜め終了時は始点、段が終わると正確に終点になります。
    const float dashProgress = SmoothStep01((progress - chargeEnd) / (1.0f - chargeEnd));
    const engine::Vector3 position = LerpVector3(boss_.attackStartPosition_, boss_.attackEndPosition_, dashProgress);
    boss_.SetTranslate(position);
    boss_.scriptedMovementThisFrame_ = true;
    velocity = {0.0f, 0.0f, 0.0f};
    boss_.UpdateFacing(boss_.lockedDirection_, 0.45f);

    // 翼が生成済みなら、突進の補間座標へ見た目を追従させる。
    if (rushWingsVisual_) {
        const float yaw = std::atan2(boss_.lockedDirection_.x, boss_.lockedDirection_.z);
        // 突進中は、翼を本体の補間位置に追従させて脈動させます。
        const float wingPulse = 1.22f + std::sin(rushStepTimer_ * 28.0f) * 0.08f;
        rushWingsVisual_->SetIsVisible(true);
        rushWingsVisual_->SetTranslate(position + engine::Vector3{0.0f, 0.78f, 0.0f});
        rushWingsVisual_->SetRotationY(yaw);
        rushWingsVisual_->SetScale({wingPulse, 1.0f, wingPulse});
        rushWingsVisual_->Update(deltaTime);
        rushWingsVisual_->UpdateWorldMatrix(true);
    }

    // 一定間隔で進行方向の後ろへ残光を出します。
    boss_.effectTimer_ -= deltaTime;

    if (boss_.effectTimer_ <= 0.0f) {
        boss_.EmitDirectedPreset(kRushWakePreset, position + engine::Vector3{0.0f, 0.42f, 0.0f},
                           {-boss_.lockedDirection_.x, 0.30f, -boss_.lockedDirection_.z},
                           1.2f + static_cast<float>(boss_.battlePhase_) * 0.18f);
        boss_.effectTimer_ += 0.11f;
    }

    // 各段のダメージは一度限りです。対象の大きさを足した水平範囲で接触候補を絞ります。
    if (!rushDamageApplied_ && boss_.GetTarget() &&
        PlanarDistance(boss_.GetTarget()->GetWorldPosition(), position) <= attack.radius + boss_.GetTarget()->GetCollisionRadius()) {
        boss_.DamageTargetAt(position, attack.radius + boss_.GetTarget()->GetCollisionRadius(), 3.4f, attack.damage,
                       DamageType::kPhysical, {boss_.lockedDirection_.x * 13.0f, 6.2f, boss_.lockedDirection_.z * 13.0f});
        rushDamageApplied_ = true;
    }

    // 段の終点で演出を出し、残りがあれば次の予兆へ進み、最終段なら翼を隠します。
    if (progress >= 1.0f) {
        boss_.EmitDirectedPreset(kLanceImpactPreset, boss_.attackEndPosition_, {-boss_.lockedDirection_.x, 0.7f, -boss_.lockedDirection_.z},
                           1.1f);
        ++rushStep_;

        // 次の段が残っていれば新しい狙いで予兆を始め、残っていなければ作成済みの翼を隠す。
        if (rushStep_ < rushCount) {
            BeginRushStep(rushStep_);
        } else if (rushWingsVisual_) {
            rushWingsVisual_->SetIsVisible(false);
        }
    }
}
