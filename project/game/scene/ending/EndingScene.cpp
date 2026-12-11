#include "game/scene/ending/EndingScene.h"
#include "CameraManager.h"
#include "InputManager.h"
#include "SceneManager.h"
#include "ScenePreloader.h"
#include "Sprite.h"
#include "VfxSequencer.h"
#include "WinApp.h"
#include "game/system/settings/GameAudioSettings.h"
#include "game/scene/PlayerCameraLook.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace {
constexpr float kArrivalSeconds = 1.35f;
constexpr float kStage4LandingStartSeconds = 0.12f;
constexpr float kStage4LandingEndSeconds = 0.88f;
constexpr char kEndingReturnLayout[] = "Resources/json/sprite/endingReturn.json";
constexpr float kPlaceSeconds = 0.62f;
constexpr float kCelebrateSeconds = 2.1f;
constexpr float kStage4CelebrationRadius = 6.25f; // 壇の手前で、王冠全体が画面に入る距離。
constexpr float kRescueRadius = 14.5f; // 物理の外周壁のさらに外側にある、復帰用の半径。
const engine::Vector3 kWalkEye{0.0f, 27.0f, 36.0f};
const engine::Vector3 kEndingEye{11.0f, 27.0f, 35.0f};
const engine::Vector3 kAt{0.0f, 0.7f, 0.0f};

float SmoothProgress(float time, float duration) {
    const float t = std::clamp(time / duration, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
}

void EndingScene::SetSceneLoadContext(const engine::SceneLoadContext& context) {
    if (context.IsSceneAsset() && context.runtimeScene == "ENDING") {
        GamePlayScene::SetSceneLoadContext(context);
        return;
    }
    engine::SceneLoadContext court;
    court.sceneAssetId = "stage4_ending";
    court.displayName = "ステージ4・エンディング";
    court.runtimeScene = "ENDING";
    court.objectLayoutPath = "Resources/json/3Dobject/stage4_ending.json";
    court.spriteLayoutPath = "Resources/json/sprite/stage4_ending_sprite.json";
    court.skyboxPath = "Resources/skybox/stage3_high_crown.dds";
    court.lightPath = "Resources/json/light/stage3_high_crown.json";
    GamePlayScene::SetSceneLoadContext(court);
}

engine::SceneLoadManifest EndingScene::BuildAsyncLoadManifest() const {
    auto manifest = GamePlayScene::BuildAsyncLoadManifest();
    manifest.AddSpriteLayout(kEndingReturnLayout);
    manifest.AddTexture("Resources/sprite/ui/settings/settings_footer_button_selected.png");
    return manifest;
}

void EndingScene::OnActivated() {
    GamePlayScene::OnActivated();
    returnOverlay_.Initialize(*this, kEndingReturnLayout);

    // 奉納や祝福で使う配置物と、島から落ちたときの復帰判定に使う床を参照する。
    for (const auto& object : GetObjects()) {
        if (object->GetName() == "Ending_Crown") crown_ = object.get();
        if (object->GetName() == "Stage4_MonumentCrown") stage4Monument_ = object.get();
        if (object->GetName() == "[Collision] Stage4_Floor") stage4Floor_ = object.get();
    }
    if (crown_) {
        crownHome_ = crown_->GetTranslate();
        crown_->SetIsVisible(false);
    }
    if (const auto* player = GetPlayer()) respawn_ = player->GetTranslate();

    auto makeText = [this](const char* path) {
        auto sprite = std::make_unique<engine::Sprite>();
        sprite->Initialize(GetSpriteCommon(), engine::Sprite::LoadTexture(path));
        sprite->SetAnchorPoint({0.5f, 0.5f});
        return sprite;
    };
    thanks_ = makeText("ui/ending/thanks.png");
    placePrompt_ = makeText("ui/ending/place.png");
    placeConfirm_ = makeText("ui/ending/place_confirm.png");
    if (GetSceneManager()->IsPlaying()) {
        LockPlayer();
        UpdateStage4Arrival();
        UpdateCamera(0.0f);
    }
}

void EndingScene::LockPlayer() {
    if (auto* player = GetPlayer(); player && !player->IsCinematicLocked()) {
        player->BeginCinematicLock();
        player->SetVelocity({});
        ownsLock_ = true;
    }
}

void EndingScene::UnlockPlayer() {
    if (auto* player = GetPlayer(); player && ownsLock_) {
        player->EndCinematicLock(true);
        ownsLock_ = false;
    }
}

bool EndingScene::IsNear(const engine::Vector3& target, float radius) const {
    const auto* player = GetPlayer();
    if (!player) return false;
    const auto delta = player->GetWorldPosition() - target;
    return std::hypot(delta.x, delta.z) <= radius && std::abs(delta.y) < 2.75f;
}

void EndingScene::KeepPlayerOnIsland() {
    auto* player = GetPlayer();
    if (!player) return;
    const auto p = player->GetTranslate();
    // 通常は配置の外周壁で止める。大きなフレーム飛びや座標変更で抜けた場合は出発点へ戻す。
    bool outside = std::hypot(p.x, p.z) > kRescueRadius;
    if (stage4Floor_) {
        const auto court = stage4Floor_->GetAabb();
        constexpr float kRecoveryMargin = 0.6f; // 衝突面での補正と場外からの復帰を分ける余白。
        outside = p.x < court.min.x - kRecoveryMargin || p.x > court.max.x + kRecoveryMargin ||
                  p.z < court.min.z - kRecoveryMargin || p.z > court.max.z + kRecoveryMargin;
    }
    if (p.y < -1.1f || outside) {
        player->SetTranslate(respawn_);
        player->SetVelocity({});
        player->UpdateWorldMatrix(true);
    }
}

void EndingScene::Update(float deltaTime) {
    // 配置編集時にタイマーを消費せず、通常の編集用シーン更新だけ行う。
    auto* sceneManager = GetSceneManager();
    if (!sceneManager || !sceneManager->IsPlaying()) {
        returnOverlay_.Close();
        UpdateFreeRoamScene(deltaTime);
        return;
    }

    // 帰還を予約した後は、ロード画面への切り替えと確認の入力を重ねない。
    if (phase_ == Phase::kExit) {
        return;
    }

    auto& input = *engine::InputManager::GetInstance();
    const auto result = returnOverlay_.Update(input, GetDebugEditor());
    // 確認が確定したフレームはプレイヤーを止め、場所に依存せずステージ選択へ移る。
    if (result == SkipConfirmationOverlay::Result::kConfirmed) {
        returnOverlay_.Close();
        phase_ = Phase::kExit;
        LockPlayer();
        sceneManager->ChangeScene("SELECT");
        return;
    }

    // 開く・取消・選択の入力は島側のジャンプや奉納に渡さず、演出の時計も進めない。
    if (result == SkipConfirmationOverlay::Result::kConsumed) {
        return;
    }

    if (phase_ == Phase::kArrival) LockPlayer();
    const bool confirm = input.IsActionTriggered("Jump");
    time_ += deltaTime;
    UpdateStage4Arrival();

    // 台座での決定を物理より先に処理し、奉納とジャンプを同時に始めない。
    if (confirm) {
        TryStartCrownPlacement();
    }

    // 先に空島の視点を確定し、移動方向や物理更新も同じカメラを参照させる。
    UpdateCamera(deltaTime);
    UpdateFreeRoamScene(deltaTime);
    KeepPlayerOnIsland();
    TryCelebrateStage4();

    UpdateIslandPhase();
}

void EndingScene::FixedUpdate(float fixedDeltaTime) {
    // 確認中と帰還の予約後は、入力を止めた状態で物理だけが動かないようにする。
    if (returnOverlay_.IsOpen() || phase_ == Phase::kExit) {
        return;
    }
    GamePlayScene::FixedUpdate(fixedDeltaTime);
}

bool EndingScene::WantsMouseLook() const {
    return phase_ != Phase::kExit && !returnOverlay_.IsOpen() && GamePlayScene::WantsMouseLook();
}

void EndingScene::TryStartCrownPlacement() {
    // 歩ける段階で、奉納する王冠があり、プレイヤーが台座に届いているときだけ奉納する。
    if (phase_ == Phase::kWalk && crown_ && IsNear(crownHome_, 3.1f)) {
        phase_ = Phase::kPlacement;
        time_ = 0.0f;
        crownFrom_ = GetPlayer()->GetWorldPosition() + engine::Vector3{0.0f, 1.7f, 0.0f};
        crown_->SetTranslate(crownFrom_);
        crown_->SetIsVisible(true);
        LockPlayer();
    }
}

void EndingScene::UpdateIslandPhase() {
    switch (phase_) {
    case Phase::kArrival:
        // 降下と着地後の静止を終えたら、操作を返す。
        if (time_ >= kArrivalSeconds) {
            phase_ = Phase::kWalk;
            time_ = 0.0f;
            UnlockPlayer();
        }
        break;

    case Phase::kPlacement:
        // 奉納中に王冠を外した場合は、移動や到着時の処理を進めない。
        if (crown_) {
            UpdateCrownPlacement();
        }
        break;

    case Phase::kCelebrate:
        // 祝福を最後まで見せてから、島を歩けるように操作を戻す。
        if (time_ >= kCelebrateSeconds) {
            UnlockPlayer();
        }
        break;

    case Phase::kWalk:
    case Phase::kExit:
        // 歩行と帰還は操作や確認結果で切り替わるため、時間で進行させない。
        break;
    }
}

void EndingScene::UpdateCrownPlacement() {
    // 現在位置を台座へ補間し、真ん中で弧が最も高くなるようにする。
    const float progress = SmoothProgress(time_, kPlaceSeconds);
    auto point = engine::Math::Lerp(crownFrom_, crownHome_, progress);
    point.y += 1.15f * std::sin(progress * std::numbers::pi_v<float>);
    crown_->SetTranslate(point);
    crown_->UpdateWorldMatrix(true);

    // 到着フレームだけ祝福が出る。段階と時刻を更新してから音とVFXを起動する。
    if (time_ >= kPlaceSeconds) {
        placed_ = true;
        phase_ = Phase::kCelebrate;
        time_ = 0.0f;
        GameAudioSettings::GetInstance()->PlaySE("ending.fanfare");
        engine::VfxSequencer::PlayOneShot("ending/celebration", crownHome_);
    }
}

void EndingScene::UpdateStage4Arrival() {
    // 台座のスポーン座標へ降り立つ。着地後の短い静止を挟み、Update()が到着演出を終えて操作を返す。
    auto* player = GetPlayer();
    if (phase_ != Phase::kArrival || !stage4Floor_ || !player) return;

    const float descent = std::clamp((time_ - kStage4LandingStartSeconds) /
        (kStage4LandingEndSeconds - kStage4LandingStartSeconds), 0.0f, 1.0f);
    const float height = 3.25f * (1.0f - descent * descent);
    player->SetTranslate(respawn_ + engine::Vector3{0.0f, height, 0.0f});
    player->UpdateWorldMatrix(true);
}

void EndingScene::TryCelebrateStage4() {
    // 到着直後や帰還中を避け、操作中に王冠の手前まで着いた一度だけ演出を始める。
    if (phase_ != Phase::kWalk || !stage4Monument_ || stage4Celebrated_) return;
    const auto origin = stage4Monument_->GetWorldPosition();
    if (!IsNear(origin, kStage4CelebrationRadius)) return;

    // 移動や視点は奪わず、王冠を基準に編集された紙吹雪と花火を時系列で再生する。
    stage4Celebrated_ = true;
    engine::VfxSequencer::PlayOneShot("ending/stage4_celebration", origin);
    GameAudioSettings::GetInstance()->PlaySE("ending.fanfare");
}

void EndingScene::UpdateCamera(float deltaTime) {
    auto* camera = engine::CameraManager::GetInstance()->GetMainCamera();
    if (!camera) return;
    auto eye = kWalkEye;
    auto target = kAt;
    float fieldOfView = 0.70f;
    if (stage4Floor_ && GetPlayer()) {
        // 会場の軸に沿って平行移動し、操作中は高さと見下ろし角を一定に保つ。
        const auto player = GetPlayer()->GetWorldPosition();
        // 並木の外の遊歩道では、視点も同じ通路に通して手前の木で自機を隠さない。
        const float laneX = std::clamp(player.x, -20.0f, 20.0f);
        const float laneZ = std::clamp(player.z, -23.0f, 29.0f);
        eye = {laneX, 11.8f, laneZ + 20.0f};
        target = {laneX, 5.1f, laneZ - 15.0f};
        fieldOfView = 0.79f;
        if (phase_ == Phase::kArrival) {
            const float progress = SmoothProgress(time_, kArrivalSeconds);
            eye += engine::Vector3{6.4f, 3.8f, 3.2f} * (1.0f - progress);
        }
    } else if (phase_ == Phase::kArrival) {
        eye = engine::Math::Lerp(engine::Vector3{13.0f, 29.0f, 43.0f}, kWalkEye, SmoothProgress(time_, kArrivalSeconds));
    } else if (placed_) {
        eye = engine::Math::Lerp(kWalkEye, kEndingEye, SmoothProgress(time_, 1.05f));
    }
    camera->SetFollowTarget(nullptr);
    camera->SetFollowMode(engine::Camera::FollowMode::kFixedPoint);

    // 台座や並木に沿うカメラ位置を維持し、操作中は注視方向だけを左右に振る。
    const bool canWalk = phase_ == Phase::kWalk || phase_ == Phase::kCelebrate;
    const float yawOffset = playerCameraLook::Update(*camera, *engine::InputManager::GetInstance(),
        deltaTime, canWalk && WantsMouseLook(), playerCameraLook::View::kFixedShot);
    const auto lookDirection = engine::Math::TransformNormal(target - eye, engine::Math::MakeRotateYMatrix(yawOffset));
    target = eye + lookDirection;
    const engine::Vector3 rotation{-std::atan2(lookDirection.y, std::hypot(lookDirection.x, lookDirection.z)),
                                     std::atan2(lookDirection.x, lookDirection.z), 0.0f};
    camera->ConfigFixedPoint(eye, rotation);
    camera->ApplyReplayView(eye, target, rotation, fieldOfView, camera->GetNearClip(), camera->GetFarClip());
    engine::CameraManager::GetInstance()->SetActiveCamera(nullptr);
    RefreshRenderCameraData();
}

void EndingScene::DrawUi() {
    BeginSpriteDrawing();
    const float width = static_cast<float>(engine::WinApp::GetClientWidth());
    const float height = static_cast<float>(engine::WinApp::GetClientHeight());
    const float scale = (std::min)(width / 1280.0f, height / 720.0f);
    auto draw = [width, height, scale](engine::Sprite* sprite, float y, float w, float h, float alpha) {
        if (!sprite) return;
        sprite->SetPosition({width * 0.5f, height * y});
        sprite->SetSize({w * scale, h * scale});
        sprite->SetColor({1, 1, 1, alpha});
        sprite->Update();
        sprite->Draw();
    };
    if (placed_) draw(thanks_.get(), 0.19f, 950.0f, 168.0f, SmoothProgress(time_ - 0.32f, 0.42f));

    // 歩行中だけ奉納の距離に応じた案内を出す。確認パネルは案内の上へ重ねる。
    if (phase_ == Phase::kWalk && crown_) {
        auto* prompt = IsNear(crownHome_, 3.1f) ? placeConfirm_.get() : placePrompt_.get();
        draw(prompt, 0.90f, 500.0f, 70.0f, 1.0f);
    }

    // エンディングの再生中は右下から確認を開ける。帰還の暗転中は案内を閉じる。
    const auto* sceneManager = GetSceneManager();
    if (sceneManager && sceneManager->IsPlaying() && phase_ != Phase::kExit) {
        returnOverlay_.Draw();
    }
}
