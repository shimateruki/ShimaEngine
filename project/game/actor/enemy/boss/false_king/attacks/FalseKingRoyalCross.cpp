#include "game/actor/enemy/boss/false_king/EnemyFalseKingSlime.Internal.h"

#include "game/actor/enemy/boss/false_king/attacks/FalseKingAttacks.h"

using namespace enemyFalseKingSlimeImplementation;

// 発動時の光線の本数と幅から、足元を中心に初期の射線を示す。
void FalseKingRoyalCross::UpdateWindup(float, const EnemyAttackDefinition& attack, float progress, const engine::Vector4& warningColor) {
    boss_.ShowRoyalBeamTelegraph(false, attack, progress, warningColor);
}

// 共用の光線を発生させてボス本体の光線更新に渡す。
void FalseKingRoyalCross::BeginActive() {
    boss_.SpawnRoyalBeams(false);
}

// 発動中は本体の水平移動を止める。光線の回転と命中はボス本体が進める。
void FalseKingRoyalCross::UpdateActive(float, const engine::Vector3&, engine::Vector3& velocity) {
    velocity.x = 0.0f;
    velocity.z = 0.0f;
}
