#pragma once
#include "BaseGimmick.h"
#include "game/system/rules/EventManager.h"

namespace engine { class BaseScene; }

// 雷の着弾を受け、導管、展開口、出現床の順に起動する水晶。
// 入口はOnTrigger。弾の命中と連続落雷から同じ起動処理へ入る。
// Target IDからの連番で、床3枚、導管6区間、端子・送り線・溝を接続する。
class GimmickThunderBridgeSwitch : public BaseGimmick {
  public:
    static constexpr const char* kTypeId = "ThunderBridgeSwitch";
    static constexpr const char* kModelPath = "Stages/stage1_crystal_bridge/crystal.obj";

    ~GimmickThunderBridgeSwitch() override;
    void Initialize(engine::Object3DCommon* common, const std::string& modelName) override;
    void Update(float deltaTime) override;
    void OnTrigger() override;
    std::unique_ptr<engine::Object3D> Clone() const override;

  private:
    void OnBulletHit(const BulletHitEvent& event);
    void UpdatePowerSequence(engine::BaseScene& scene, float deltaTime);
    void ResetPower(engine::BaseScene& scene);
    void SetAttachmentVisible(engine::BaseScene& scene, std::int32_t offset, bool visible) const;
    bool HasVisibleFloor(engine::BaseScene& scene) const;

    EventManager::SubscriptionId bulletHit_ = EventManager::kInvalidSubscriptionId;
    engine::Vector4 idleColor_ = {0.42f, 0.77f, 0.91f, 1.0f};
    float idleEmissive_ = 0.22f;
    float elapsed_ = 0.0f;   // 命中からの経過秒数。
    std::int32_t nextWire_ = 0;
    std::int32_t nextFloor_ = 0;
    bool powered_ = false;
    bool initializedForPlay_ = false;
};
