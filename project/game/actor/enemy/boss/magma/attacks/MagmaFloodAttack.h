#pragma once

#include "MagmaAttack.h"

// 溶岩奔流の予兆と設置を担当する。時間差で出現するセルの描画と命中は EnemyMagmaSlime が更新する。
class MagmaFloodAttack final : public MagmaAttack {
public:
    using MagmaAttack::MagmaAttack;

    // 確定した向きで溶岩流の進路を予告する。progress は予兆の進行度で 0 から 1。
    void UpdateWindup(float deltaTime, const EnemyAttackDefinition& definition, float progress) override;

    // 進路に沿って、発生時刻をずらした十個のセルを場へ登録する。
    void BeginActive() override;

    // 溶岩だけが前進するよう、発動中のボスの水平速度を止める。
    void UpdateActive(float deltaTime, engine::Vector3& velocity) override;
};
