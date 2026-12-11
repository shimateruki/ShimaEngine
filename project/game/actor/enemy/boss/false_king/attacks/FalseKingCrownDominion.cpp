#include "game/actor/enemy/boss/false_king/EnemyFalseKingSlime.Internal.h"

#include "game/actor/enemy/boss/false_king/attacks/FalseKingAttacks.h"

using namespace enemyFalseKingSlimeImplementation;

// 光線に続いて落とす槍の初期着弾点を用意する。
void FalseKingCrownDominion::BeginWindup(const EnemyAttackDefinition&) {
    boss_.PrepareLanceTargets(true);
}

// 発動時の光線の本数と幅から、足元を中心に初期の射線を示す。
void FalseKingCrownDominion::UpdateWindup(float, const EnemyAttackDefinition& attack, float progress, const engine::Vector4& warningColor) {
    boss_.ShowRoyalBeamTelegraph(true, attack, progress, warningColor);
}

// 光線を起動して紋章を準備し、追加の槍までの間隔を設定する。
void FalseKingCrownDominion::BeginActive() {
    boss_.SpawnRoyalBeams(true);
    dominionSigilVisual_ =
        boss_.CreateRoyalMesh("FalseKing_DominionSigil", kDominionSigilModel, {1.0f, 1.0f, 1.0f, 1.0f}, 2.15f);
    // 紋章の作成に成功したら、領域更新で表示するまでは非表示にしておく。
    if (dominionSigilVisual_) {
        dominionSigilVisual_->SetIsVisible(false);
        dominionSigilVisual_->UpdateWorldMatrix(true);
    }

    dominionLanceTimer_ = 0.32f;
    engine::VfxSequencer::PlayOneShot(kDominionSequence, boss_.FindGroundPoint(boss_.GetTranslate()), {2.4f, 2.4f, 2.4f});
}

// 本体はその位置に留まり、紋章と追加の槍を更新する。光線はボス本体が進める。
void FalseKingCrownDominion::UpdateActive(float deltaTime, const engine::Vector3&, engine::Vector3& velocity) {
    velocity.x = 0.0f;
    velocity.z = 0.0f;
    UpdateDominion(deltaTime);
}

void FalseKingCrownDominion::UpdateDominion(float deltaTime) {
    // 画面を一度に槍で埋めず、回転する帯状の着弾点を段階的に生成します。
    // 槍の発射待ちとは別に、魔法陣はボスの頭上に追従させ続けます。
    if (dominionSigilVisual_) {
        const float duration = (std::max)(boss_.attackStateDuration_, 0.01f);
        const float progress = 1.0f - std::clamp(boss_.attackTimer_ / duration, 0.0f, 1.0f);
        const float pulse = 2.45f + std::sin(progress * kPi * 10.0f) * 0.14f;
        dominionSigilVisual_->SetIsVisible(true);
        dominionSigilVisual_->SetTranslate(boss_.GetTranslate() + engine::Vector3{0.0f, 4.8f, 0.0f});
        dominionSigilVisual_->SetRotationY(boss_.idleTimer_ * 1.7f);
        dominionSigilVisual_->SetScale({pulse, 1.0f, pulse});
        dominionSigilVisual_->Update(deltaTime);
        dominionSigilVisual_->UpdateWorldMatrix(true);
    }

    // 魔法陣を更新した後で発射間隔を進め、待ち時間が残っていれば槍の処理だけ省きます。
    dominionLanceTimer_ -= deltaTime;

    if (dominionLanceTimer_ > 0.0f) {
        return;
    }

    boss_.PrepareLanceTargets(true);

    // 一度に全面を埋めず、6本ずつの回転帯にして必ず抜け道を残します。
    const std::int32_t bandOffset = (boss_.actionIndex_ * 5) % static_cast<std::int32_t>(boss_.lanceTargets_.size());

    for (std::int32_t index = 0; index < 6; ++index) {
        const std::int32_t targetIndex = (bandOffset + index * 3) % static_cast<std::int32_t>(boss_.lanceTargets_.size());
        boss_.SpawnCrownLance(boss_.lanceTargets_[static_cast<size_t>(targetIndex)], static_cast<float>(index) * 0.055f);
    }

    // 次回の着弾帯をずらすため発射回数を進め、経過した時間を残したまま次の間隔を加えます。
    ++boss_.actionIndex_;
    dominionLanceTimer_ += kDominionLanceInterval;
}
