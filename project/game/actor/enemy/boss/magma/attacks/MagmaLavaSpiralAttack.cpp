#define NOMINMAX
#include "MagmaLavaSpiralAttack.h"
#include "game/actor/enemy/boss/magma/EnemyMagmaSlime.Internal.h"

#include "MeshRenderer.h"

#include <algorithm>
#include <cmath>
#include <utility>

using namespace enemyMagmaSlimeImplementation;

void MagmaLavaSpiralAttack::UpdateWindup(float, const EnemyAttackDefinition& definition, float progress) {
    boss_.ShowAttackTelegraphCircle(boss_.GetTranslate(), definition.maxRange, progress, kWarningColor);
}

void MagmaLavaSpiralAttack::BeginActive() {
    // 三波を六方向へずらして配置し、波ごとに曲がる向きと発生時刻を変える。
    const EnemyAttackDefinition& attack = boss_.GetAttackDefinition(kLavaSpiralAttackId);
    const engine::Vector3 origin = boss_.FindGroundPoint(boss_.GetTranslate());
    const float baseAngle = std::atan2(boss_.lockedDirection_.x, boss_.lockedDirection_.z);
    constexpr std::int32_t kWaveCount = 3;
    constexpr std::int32_t kSpokesPerWave = 6;

    for (std::int32_t wave = 0; wave < kWaveCount; ++wave) {
        const float waveOffset = static_cast<float>(wave) * kPi / 6.0f;

        for (std::int32_t spoke = 0; spoke < kSpokesPerWave; ++spoke) {
            const float angle = baseAngle + waveOffset + static_cast<float>(spoke) * kPi / 3.0f;
            EnemyMagmaSlime::MagmaSurge surge;
            surge.visual =
                boss_.CreateMagmaVisual("MagmaSlime_Spiral_" + std::to_string(boss_.magmaSurges_.size()), "Primitives/Semicircle",
                                  engine::MaterialType::kMagma, {1.0f, 0.12f, 0.004f, 0.98f}, 3.0f);
            // 溶岩面を描けない波は、波頭や残留床も生成せず飛ばす。
            if (!surge.visual) {
                continue;
            }

            surge.crestVisual =
                boss_.CreateMagmaVisual("MagmaSlime_SpiralCrest_" + std::to_string(boss_.magmaSurges_.size()), "Primitives/sphere",
                                  engine::MaterialType::kFire, {1.0f, 0.19f, 0.012f, 0.88f}, 2.85f);
            surge.origin = origin;
            surge.direction = {std::sin(angle), 0.0f, std::cos(angle)};
            surge.delay = static_cast<float>(wave) * 0.20f + static_cast<float>(spoke) * 0.018f;
            surge.lifetime = 1.16f + static_cast<float>(wave) * 0.08f;
            surge.maxDistance = attack.maxRange * (0.84f + static_cast<float>(wave) * 0.08f);
            surge.radius = (std::max)(0.85f, attack.radius * (0.70f + static_cast<float>(wave) * 0.05f));
            surge.curveAmount = (wave % 2 == 0 ? 1.0f : -1.0f) * (0.28f + static_cast<float>(wave) * 0.06f);
            surge.leavesPool = spoke % 2 == 0;
            surge.visual->SetTranslate(origin + engine::Vector3{0.0f, 0.07f, 0.0f});
            surge.visual->SetRotationY(angle);
            surge.visual->SetScale({surge.radius * 2.35f, 0.24f, surge.radius * 1.72f});
            surge.visual->SetIsVisible(false);
            surge.visual->UpdateWorldMatrix(true);

            // 波頭の炎を作れた場合は初期の位置と大きさを与え、発生時刻まで隠す。
            if (surge.crestVisual) {
                surge.crestVisual->SetTranslate(origin + engine::Vector3{0.0f, surge.radius * 0.46f, 0.0f});
                surge.crestVisual->SetScale({surge.radius * 1.54f, surge.radius * 1.05f, surge.radius * 1.54f});
                surge.crestVisual->SetIsVisible(false);

                // 炎用の材質パラメーターを取得できた場合は、波頭の揺れ・発光・見かけの倍率を設定する。
                if (engine::MeshRenderer* renderer = surge.crestVisual->GetMeshRenderer()) {
                    // 材質の設定を取得できる波頭だけ、炎の揺れと形状を調整する。
                    if (engine::MeshRenderer::WaterParamForGpu* fire = renderer->GetWaterParamData()) {
                        fire->effectType = 2.0f;
                        fire->waveSpeed = 3.1f;
                        fire->waveFrequency = 3.6f;
                        fire->effectScale = 1.04f;
                        fire->effectSoftness = 0.48f;
                        fire->effectIntensity = 1.58f;
                        fire->billboardScale = 0.88f;
                        fire->effectScaleX = 1.20f;
                        fire->effectScaleY = 0.74f;
                    }
                }

                surge.crestVisual->UpdateWorldMatrix(true);
            }

            // 波頭が作れなくても、溶岩面があれば時間差で更新する一覧へ渡す。
            boss_.magmaSurges_.push_back(std::move(surge));
        }
    }

    boss_.EmitDirectedPreset(kSpiralSurgePreset, origin, {0.0f, 1.0f, 0.0f}, 1.52f);
}

void MagmaLavaSpiralAttack::UpdateActive(float, engine::Vector3& velocity) {
    velocity.x = 0.0f;
    velocity.z = 0.0f;
}
