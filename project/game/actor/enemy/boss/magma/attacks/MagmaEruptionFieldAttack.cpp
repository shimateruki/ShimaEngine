#define NOMINMAX
#include "MagmaEruptionFieldAttack.h"
#include "game/actor/enemy/boss/magma/EnemyMagmaSlime.Internal.h"

#include <algorithm>
#include <cmath>

using namespace enemyMagmaSlimeImplementation;

void MagmaEruptionFieldAttack::BeginWindup() {
    PrepareEruptionTargets();
}

void MagmaEruptionFieldAttack::OnAimUpdated() {
    PrepareEruptionTargets();
}

void MagmaEruptionFieldAttack::PrepareEruptionTargets() {
    // 中心・前後・左右・斜めを照準の向きに合わせて並べ、地面へ投影する。
    const engine::Vector3 side = {boss_.lockedDirection_.z, 0.0f, -boss_.lockedDirection_.x};
    const std::array<engine::Vector3, 9> pattern = {
        boss_.lockedTargetPosition_,
        boss_.lockedTargetPosition_ + boss_.lockedDirection_ * 3.0f,
        boss_.lockedTargetPosition_ - boss_.lockedDirection_ * 2.7f,
        boss_.lockedTargetPosition_ + side * 3.0f,
        boss_.lockedTargetPosition_ - side * 3.0f,
        boss_.lockedTargetPosition_ + boss_.lockedDirection_ * 2.15f + side * 2.55f,
        boss_.lockedTargetPosition_ + boss_.lockedDirection_ * 2.15f - side * 2.55f,
        boss_.lockedTargetPosition_ - boss_.lockedDirection_ * 2.0f + side * 2.65f,
        boss_.lockedTargetPosition_ - boss_.lockedDirection_ * 2.0f - side * 2.65f,
    };

    for (std::size_t index = 0; index < pattern.size(); ++index) {
        eruptionTargets_[index] = boss_.FindGroundPoint(pattern[index]);
    }
}

void MagmaEruptionFieldAttack::UpdateWindup(float, const EnemyAttackDefinition& definition, float progress) {
    boss_.ShowAttackTelegraphImpactAreas(eruptionTargets_.data(), eruptionTargets_.size(), definition.radius, progress,
                                         kWarningColor);
}

void MagmaEruptionFieldAttack::BeginActive() {
    nextPillarIndex_ = 0;
    timeToNextPillar_ = 0.0f;
}

void MagmaEruptionFieldAttack::UpdateActive(float deltaTime, engine::Vector3&) {
    timeToNextPillar_ -= deltaTime;

    // 予定時刻を複数またいだ場合も、準備した噴火地点を飛ばさず順に進める。
    while (nextPillarIndex_ < static_cast<std::int32_t>(eruptionTargets_.size()) && timeToNextPillar_ <= 0.0f) {
        SpawnNextMagmaPillar();
        ++nextPillarIndex_;
        timeToNextPillar_ += kEruptionInterval;
    }
}

void MagmaEruptionFieldAttack::SpawnNextMagmaPillar() {
    // 番号が準備済みの噴火地点に対応しなければ、柱を登録しない。
    if (nextPillarIndex_ < 0 || nextPillarIndex_ >= static_cast<std::int32_t>(eruptionTargets_.size())) {
        return;
    }

    const EnemyAttackDefinition& attack = boss_.GetAttackDefinition(kEruptionFieldAttackId);
    const float step = static_cast<float>(nextPillarIndex_);
    boss_.SpawnMagmaPillar(eruptionTargets_[static_cast<std::size_t>(nextPillarIndex_)],
                         (std::max)(1.05f, attack.radius * (0.72f + std::fmod(step, 3.0f) * 0.06f)),
                         6.8f + std::fmod(step, 3.0f) * 0.72f, 0.92f, 0.0f, kEruptionFieldAttackId);
}
