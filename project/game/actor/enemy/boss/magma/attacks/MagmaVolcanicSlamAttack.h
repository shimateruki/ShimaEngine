#pragma once

#include "MagmaAttack.h"

// 火山プレスの予兆と跳躍を進め、着地したフレームで攻撃を開始する。
// 場に残る衝撃波や柱は EnemyMagmaSlime が保持し、後続のフレームで更新する。
class MagmaVolcanicSlamAttack final : public MagmaAttack {
  public:
    using MagmaAttack::MagmaAttack;

    // 照準した地面に着弾の範囲を示す。progress は予兆開始からの進行率。
    void UpdateWindup(float deltaTime, const EnemyAttackDefinition& definition, float progress) override;
    // 跳躍の起点と着地点を確定し、共通モーターによる地上移動を止める。
    void BeginActive() override;
    // 跳躍軌道に本体を置き、着地の条件を満たしたら衝撃波と噴火を登録する。
    void UpdateActive(float deltaTime, engine::Vector3& velocity) override;

  private:
    // 接地を確定し、残留する攻撃を登録してから着地点の即時ダメージを処理する。
    void ImpactVolcanicSlam();

    engine::Vector3 startPosition_{}; // 跳躍の開始時点のワールド座標。
    engine::Vector3 endPosition_{}; // 最大射程内の地面に合わせた着地点のワールド座標。
    bool impactSpawned_ = false; // 今回の跳躍で着地時の処理を済ませたか。
};
