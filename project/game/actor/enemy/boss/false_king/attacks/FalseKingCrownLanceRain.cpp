#include "game/actor/enemy/boss/false_king/EnemyFalseKingSlime.Internal.h"

#include "game/actor/enemy/boss/false_king/attacks/FalseKingAttacks.h"

using namespace enemyFalseKingSlimeImplementation;

// 形態に応じた着弾点を固定し、予兆の時間に収まるように射出口と発射の時刻を予約する。
void FalseKingCrownLanceRain::BeginWindup(const EnemyAttackDefinition&) {
    boss_.PrepareLanceTargets(false);
    const std::int32_t count = GetCrownLanceCount();
    const float firstGateDelay = boss_.attackStateDuration_ * 0.08f;
    const float gateSequenceDuration = boss_.attackStateDuration_ * 0.62f;

    for (std::int32_t index = 0; index < count; ++index) {
        const float sequenceRate = count > 1 ? static_cast<float>(index) / static_cast<float>(count - 1) : 0.0f;
        const float gateDelay = firstGateDelay + gateSequenceDuration * sequenceRate;
        const float launchAt = boss_.attackStateDuration_ + static_cast<float>(index) * kLanceInterval;
        const float readyDuration = (std::max)(0.08f, launchAt - gateDelay - 0.24f);
        boss_.SpawnCrownLance(boss_.lanceTargets_[static_cast<size_t>(index)], gateDelay, readyDuration);
    }

    boss_.actionIndex_ = count;
}

// 予約した槍の着弾地点を、発動まで地面に表示する。
void FalseKingCrownLanceRain::UpdateWindup(float, const EnemyAttackDefinition& attack, float progress, const engine::Vector4& warningColor) {
    const size_t count = static_cast<size_t>(GetCrownLanceCount());
    boss_.ShowAttackTelegraphReadableImpactAreas(boss_.lanceTargets_.data(), count, attack.radius, progress, warningColor);
}

// 予兆中に予約した分から発動を始める。
void FalseKingCrownLanceRain::UpdateActive(float, const engine::Vector3&, engine::Vector3&) {
    const std::int32_t count = GetCrownLanceCount();

    // 未予約の槍があれば、発射間隔を複数越えたフレームでも未処理分を順に追加する。
    while (boss_.actionIndex_ < count && boss_.actionTimer_ <= 0.0f) {
        boss_.SpawnNextCrownLance(false);
        ++boss_.actionIndex_;
        boss_.actionTimer_ += kLanceInterval;
    }
}

// 発動時の発生番号は、予兆中に予約した本数まで進めておく。
std::int32_t FalseKingCrownLanceRain::GetInitialActionIndex() const {
    return GetCrownLanceCount();
}

std::int32_t FalseKingCrownLanceRain::GetCrownLanceCount() const {
    // 準備、地面への予告、発射側で同じ形態別の本数を使う。
    switch (boss_.battlePhase_) {
    case 1:
        return 10;
    case 2:
        return 14;
    default:
        return 18;
    }
}
