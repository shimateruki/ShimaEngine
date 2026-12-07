#pragma once

#include "game/scene/gameplay/GamePlayScene.h"

// 操作と描画はGamePlaySceneから使い、空島への到着・王冠の奉納・帰還を管理する。
// 主な入口はOnActivated()、Update()、DrawUi()。島の配置物はGamePlaySceneが所有する。
class EndingScene final : public GamePlayScene {
public:
    // Scene Assetをエディターで開いた場合は、その配置を使う。通常遷移ではステージ4の会場を読み込む。
    void SetSceneLoadContext(const SceneLoadContext& context) override;
    void OnActivated() override;
    void Update(float deltaTime) override;
    void DrawUi() override;
    std::string GetName() override { return "Ending Island"; }

private:
    enum class Phase { kArrival, kWalk, kPlacement, kCelebrate, kExit };
    // 経過時刻は現在の段階に入ってからの秒。段階が切り替わるたびに0へ戻す。
    Phase phase_ = Phase::kArrival;
    float time_ = 0.0f;
    bool ownsLock_ = false; // 到着・奉納で止めた操作だけを、このシーンの完了時に戻す。
    bool placed_ = false;
    engine::Object3D* crown_ = nullptr;
    engine::Object3D* exit_ = nullptr;
    engine::Object3D* stage4ExitLight_ = nullptr; // 出口の石枠に合わせた、祝福後の発光面。
    engine::Object3D* stage4Monument_ = nullptr; // ステージ4で祝福の位置を決める、展示された王冠。
    bool stage4Celebrated_ = false; // 同じ滞在中に王冠へ近づき直しても、祝福を重ねない。
    engine::Object3D* stage4Floor_ = nullptr; // 会場の歩ける広さを示す、配置済みの主床。
    engine::Vector3 crownHome_{};
    engine::Vector3 crownFrom_{};
    engine::Vector3 respawn_{}; // 壁を越える異常が起きた場合に戻す、島の内側のワールド座標。
    std::unique_ptr<engine::Sprite> thanks_;
    std::unique_ptr<engine::Sprite> placePrompt_;
    std::unique_ptr<engine::Sprite> placeConfirm_;
    std::unique_ptr<engine::Sprite> exitPrompt_;

    // 物理更新前に決定入力で奉納か帰還を開始する。
    void HandleIslandConfirm(SceneManager& sceneManager);
    // 物理更新後に、経過秒に応じて現在の段階を進める。
    void UpdateIslandPhase();
    // 台座へ王冠を運び、到着時に一度だけ祝福へ移る。
    void UpdateCrownPlacement();
    void UpdateStage4Arrival();
    void TryCelebrateStage4();
    void UpdateStage4ExitLight();
    void UpdateCamera(float deltaTime);
    void KeepPlayerOnIsland();
    bool IsNear(const engine::Vector3& worldPosition, float radius) const;
    void LockPlayer();
    void UnlockPlayer();
};
