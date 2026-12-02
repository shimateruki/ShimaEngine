#pragma once

#include "MagmaAttack.h"
#include "engine/graphics/3d/object/Object3D.h"

#include <array>
#include <cstdint>
#include <memory>

// 予兆と地上突進を進め、進路・命中・本体に付く炎を管理する。
// 場に残る溶岩床は EnemyMagmaSlime が保持し、次の技の間も更新する。
class MagmaLavaRushAttack final : public MagmaAttack {
  public:
    using MagmaAttack::MagmaAttack;

    // 照準の向きを予兆線へ反映する。progress は予兆開始からの進行率。
    void UpdateWindup(float deltaTime, const EnemyAttackDefinition& definition, float progress) override;
    // 地表で進路を固定し、着火と最初の粒子を準備する。
    void BeginActive() override;
    // 経過秒から進路上の位置・残留床・命中を進め、通常の移動速度はゼロにする。
    void UpdateActive(float deltaTime, engine::Vector3& velocity) override;
    // 撃破や遭遇のリセットで、本体に付く炎を解放する。
    void ClearVisuals();

    // 先頭の炎が存在すれば、特殊材質パスでの描画を要求する。
    bool HasSpecialVisuals() const;
    // 表示中の炎を、溶岩などと同じ特殊材質パスの決められた位置で描く。
    void DrawSpecialVisuals(std::uint32_t depthSrvHandle, std::uint32_t grabSrvHandle);

  private:
    // 終点の衝撃と床を登録し、突進中の炎を解放する。
    void FinishRush();
    // 生成されていない炎を補い、流れを材質に設定する。
    void EnsureRushFlameVisuals();
    // ワールド座標の本体位置に炎を追従させる。progress は発動中の進行率、deltaTime は秒。
    void UpdateRushFlameVisuals(const engine::Vector3& position, float progress, float deltaTime);

    engine::Vector3 startPosition_{}; // 突進開始時に地面へ合わせたワールド座標。
    engine::Vector3 endPosition_{}; // 同じ進路上で固定した終点のワールド座標。
    float poolTimer_ = 0.0f; // 次の残留床を置くまでの秒数。
    bool hasHitTarget_ = false; // 今回の突進で標的への直接命中を一度処理したか。
    bool hasCreatedImpact_ = false; // 終点の衝撃・残留床を生成済みか。
    std::array<std::unique_ptr<engine::Object3D>, 5> flameVisuals_{}; // 突進中に本体へ追従する炎。
};
