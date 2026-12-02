#define NOMINMAX
#include "MagmaFloodAttack.h"
#include "game/actor/enemy/boss/magma/EnemyMagmaSlime.Internal.h"

#include <cmath>
#include <utility>

using namespace enemyMagmaSlimeImplementation;

void MagmaFloodAttack::UpdateWindup(float, const EnemyAttackDefinition& definition, float progress) {
    boss_.ShowAttackTelegraphLine(boss_.GetTranslate(), boss_.lockedDirection_, definition.maxRange,
                                  definition.radius * 2.0f, progress, kWarningColor);
}

void MagmaFloodAttack::BeginActive() {
    // 攻撃方向に十個のセルを時間差で並べ、途中のセルだけ残留床を作る。
    const EnemyAttackDefinition& attack = boss_.GetAttackDefinition(kMagmaFloodAttackId);
    const engine::Vector3 origin = boss_.FindGroundPoint(boss_.GetTranslate());
    const engine::Vector3 side = {boss_.lockedDirection_.z, 0.0f, -boss_.lockedDirection_.x};
    boss_.floodDamageTimer_ = 0.0f;
    constexpr std::int32_t kCellCount = 10;

    for (std::int32_t index = 0; index < kCellCount; ++index) {
        EnemyMagmaSlime::MagmaFloodCell cell;
        const float distance = attack.maxRange * (static_cast<float>(index) + 0.55f) / static_cast<float>(kCellCount);
        const float meander = std::sin(static_cast<float>(index) * 1.4f) * 0.20f;
        cell.position = boss_.FindGroundPoint(origin + boss_.lockedDirection_ * distance + side * meander);
        cell.direction = boss_.lockedDirection_;
        cell.position.y += 0.09f;
        cell.delay = static_cast<float>(index) * 0.115f;
        cell.lifetime = 1.65f + static_cast<float>(index) * 0.035f;
        cell.radius = attack.radius * (0.93f + 0.07f * std::sin(index * 2.1f));
        cell.leavesPool = index == 2 || index == 5 || index == 8;
        cell.surface = boss_.CreateMagmaVisual("MagmaSlime_FloodSurface_" + std::to_string(index), "Primitives/cylinder",
                                         engine::MaterialType::kMagma, {0.80f, 0.09f, 0.008f, 0.93f}, 2.3f);
        cell.crest = boss_.CreateMagmaVisual("MagmaSlime_FloodCrest_" + std::to_string(index), "Primitives/sphere",
                                       engine::MaterialType::kMagma, {1.0f, 0.26f, 0.03f, 0.92f}, 2.9f);
        // 土台の描画物が無ければ、命中判定や残留床を持つセルも登録しない。
        if (!cell.surface) {
            continue;
        }

        // 土台と生成できた波頭を隠し、セルごとの発生時刻まで待機させる。
        cell.surface->SetIsVisible(false);
        if (cell.crest) {
            cell.crest->SetIsVisible(false);
        }
        boss_.magmaFloodCells_.push_back(std::move(cell));
    }
}

void MagmaFloodAttack::UpdateActive(float, engine::Vector3& velocity) {
    velocity.x = 0.0f;
    velocity.z = 0.0f;
}
