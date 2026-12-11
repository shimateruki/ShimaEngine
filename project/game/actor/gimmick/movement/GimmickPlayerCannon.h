#pragma once

#include "BaseGimmick.h"
#include "game/ui/SpriteGuideLayout.h"

namespace engine { class BaseScene; }
class Player;
namespace engine { class Camera; }

// プレイヤー用砲台。モデルの目印から乗り降り経路を作り、GamePlaySceneの通常更新で入力を受け取る。
// Playerは操作や衝突の停止と復元、SpriteGuideLayoutは案内のレイアウトと描画を担当する。
class GimmickPlayerCannon final : public BaseGimmick {
public:
    static constexpr const char* kTypeId = "PlayerCannon";
    static constexpr const char* kModelPath = "Gimmicks/fuse_player_launcher";

    void Initialize(engine::Object3DCommon* common, const std::string& modelName) override;
    std::unique_ptr<engine::Object3D> Clone() const override;

    // 通常更新のPlayerより先に呼ぶ。deltaTimeは秒、jumpPressedは押したフレームだけtrue。
    static void UpdateScene(engine::BaseScene& scene, float deltaTime, bool jumpPressed, bool gamepadMode);
    // HUDのSprite描画中に呼び、選択した砲台の案内をPlayer付近に投影する。
    static void DrawScenePrompt(const engine::BaseScene& scene, engine::Camera* camera);
    // シーンを離れる際やPlay停止時に、乗員を元の足場へ戻す。
    static void ResetScene(engine::BaseScene& scene);

private:
    enum class Phase { kIdle, kBoarding, kSeated, kDismounting };
    struct Anchors {
        engine::Vector3 entry;
        engine::Vector3 muzzle;
        engine::Vector3 seat;
    };

    // 砲台の目印が揃う場合だけ、モデルのローカル座標を返す。
    bool ReadAnchors(Anchors& anchors) const;
    // 受付範囲は正面側だけ。距離は候補の比較に使うローカル単位の二乗距離。
    bool FindApproach(const Player& player, Anchors& anchors, float& distanceSquared) const;
    bool BeginBoarding(Player& player, const Anchors& anchors);
    void AdvanceRide(Player& player, float deltaTime, bool jumpPressed);
    void ResetRide();
    // 砲身内の座席と乗り込む前の足元を、同じ砲口を通る経路で結ぶ。progressは0から1。
    void ApplyRidePose(Player& player, float progress) const;
    void UpdatePrompt(engine::SpriteCommon* common, bool gamepadMode, bool gettingOff);

    float approachRadius_ = 1.10f; // 砲口前の受付半径。モデルのローカル単位。
    float promptWidth_ = 0.12f; // 画面幅に対する案内の割合。
    float promptHeight_ = 1.13f; // 自機の足元から案内を出す高さ。ワールド単位。
    Phase phase_ = Phase::kIdle;
    float elapsed_ = 0.0f; // 乗る・降りる移動を開始してからの秒数。
    engine::Vector3 returnPosition_{}; // 乗る直前に接地していたプレイヤーの位置。
    engine::Vector3 muzzlePosition_{}; // 砲口中央を通るときのプレイヤーの足元。
    engine::Vector3 seatPosition_{}; // 着座中のプレイヤーの足元。
    float returnYaw_ = 0.0f; // 降りるときに復元する移動方向。ラジアン。
    float seatYaw_ = 0.0f; // 砲口へ向く移動方向。ラジアン。
    SpriteGuideLayout boardPrompt_;
    SpriteGuideLayout exitPrompt_;
    SpriteGuideLayout* visiblePrompt_ = nullptr; // HUDが今回描く所有済みの案内。
};

