#pragma once

#include "MagmaAttack.h"
#include "engine/graphics/effect/EffectObject3D.h"

#include <array>
#include <cstdint>
#include <memory>

// 三柱炎陣・爆炎柱を担当する。ボスの照準から柱の位置を求め、予兆と命中判定を同じ地点で進める。
// 予兆・発動は攻撃段階から、描画はボスの半透明・特殊材質パスから呼ばれる。
class MagmaFireColumnAttack final : public MagmaAttack {
  public:
    using MagmaAttack::MagmaAttack;

    void BeginWindup() override;
    void UpdateWindup(float deltaTime, const EnemyAttackDefinition& definition, float progress) override;
    void BeginActive() override;
    void UpdateActive(float deltaTime, engine::Vector3& velocity) override;
    void BeginRecovery() override;
    void ClearVisuals();

    bool HasSpecialVisuals() const;
    void DrawSpecialVisuals(std::uint32_t depthSrvHandle, std::uint32_t grabSrvHandle);
    void DrawTransparent(ID3D12Resource* pointLightResource, ID3D12Resource* spotLightResource);
    void DrawTransparentForCamera(engine::Camera* camera, ID3D12Resource* pointLightResource,
                                  ID3D12Resource* spotLightResource, std::int32_t previewBufferIndex);

  private:
    // 本体の位置と固定済みの照準から、地表上の柱の座標を求める。
    void PrepareFireColumnTargets();
    void CreateFireColumnSigils();
    void UpdateFireColumnSigils(float deltaTime);

    // 最後の要素は中央の主柱、先頭3要素は外周の柱。
    std::array<std::unique_ptr<engine::Object3D>, 4> fireColumnVisuals_{};
    // 主柱の紋章は末尾。外周の紋章は柱と同じ番号で対応する。
    std::array<std::unique_ptr<engine::EffectObject3D>, 4> fireColumnSigils_{};
    std::array<std::unique_ptr<engine::EffectObject3D>, 3> fireColumnLinks_{};

    engine::Vector3 fireColumnCenter_{}; // 中央の主柱のワールド座標。
    std::array<engine::Vector3, 3> fireColumnOuterPositions_{}; // 外周3本のワールド座標。
    float fireColumnDamageTimer_ = 0.0f; // 中央の再命中までの残り秒数。
};
