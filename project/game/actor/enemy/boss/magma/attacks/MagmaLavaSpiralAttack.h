#pragma once

#include "MagmaAttack.h"

// 螺旋溶岩波の予兆と設置を担当する。波の移動・命中・寿命は EnemyMagmaSlime が更新する。
class MagmaLavaSpiralAttack final : public MagmaAttack {
public:
    using MagmaAttack::MagmaAttack;

    // 波の広がる範囲を円で予告する。progress は予兆の進行度で 0 から 1。
    void UpdateWindup(float deltaTime, const EnemyAttackDefinition& definition, float progress) override;

    // 曲がる向きと発生時刻をずらした三波を場へ登録する。
    void BeginActive() override;

    // 発動中はボスの水平速度を止め、生成済みの波の進行は場の更新に任せる。
    void UpdateActive(float deltaTime, engine::Vector3& velocity) override;
};
