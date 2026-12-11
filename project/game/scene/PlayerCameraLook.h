#pragma once

#include "Camera.h"
#include "CameraManager.h"
#include "InputManager.h"
#include "SceneManager.h"
#include "engine/editor/graphics/camera/CameraEditor.h"
#include "game/system/settings/GameSettingsManager.h"
#include "game/ui/SettingsMenuOverlay.h"

namespace playerCameraLook {
enum class View { kFollow, kFixedShot };

// シーンが許可したフレームだけ、感度・反転を適用して入力をCameraへ渡す。
// 固定ショットでは、シーンの注視方向に重ねる横角度（ラジアン）を返す。
inline float Update(engine::Camera& camera, const engine::InputManager& input,
    float deltaTime, bool sceneAllowsLook, View view = View::kFollow) {
    const auto& scenes = *engine::SceneManager::GetInstance();
    // メニューや演出が入力を持つ間は見回しを渡さず、以前の角度も解除する。
    if (!sceneAllowsLook || !scenes.IsPlaying() || scenes.IsTransitioning() ||
        !camera.IsInputEnabled() || engine::CameraEditor::GetInstance()->IsEditorMode() ||
        engine::CameraManager::GetInstance()->GetActiveCameraOverride() || SettingsMenuOverlay::IsAnyActive()) {
        camera.ResetGuidedPeek();
        return 0.0f;
    }

    const auto mode = camera.GetFollowMode();
    // ロックオンなどが向きを保持している追従モードでは、手動入力を重ねない。
    if (view == View::kFollow && mode != engine::Camera::FollowMode::kAimable &&
        mode != engine::Camera::FollowMode::kFirstPerson) {
        camera.ResetGuidedPeek();
        return 0.0f;
    }

    const auto& settings = *GameSettingsManager::GetInstance();
    camera.SetRotationSensitivity(settings.GetCameraSensitivity());
    // 固定ショットと誘導構図は、同じ横入力から異なる構図に角度を重ねる。
    if (view == View::kFixedShot || camera.IsGuidedGameplay()) {
        const auto mouse = settings.ApplyCameraLookInversion(input.GetMouseMoveDelta());
        const auto stick = settings.ApplyCameraLookInversion(input.GetRightStick());
        if (view == View::kFixedShot) return camera.UpdateFixedShotPeek(mouse.x, stick.x, deltaTime);
        camera.UpdateGuidedPeek(mouse.x, stick.x, deltaTime);
        return 0.0f;
    }

    // 自由視点では既存の二軸入力と回転方式を使う。
    const auto look = settings.ApplyCameraLookInversion(input.GetCameraLookDelta(deltaTime));
    if (look.x != 0.0f || look.y != 0.0f) camera.AddRotation(look);
    return 0.0f;
}
}
