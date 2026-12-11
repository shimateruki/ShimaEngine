#include <cstdint>
#include <unordered_set>
#define NOMINMAX
#include "Camera.h"
#include "Easing.h"
#include <numbers>
#include <limits>
#include "WinApp.h" 
#include "DirectXCommon.h"
#include <algorithm> // std::min, std::max
#include "imgui.h"
#include "ImGuizmo.h"
#include "Object3D.h"
#include "engine/utility/math/AnimationInterpolation.h"
#include <cmath>
#include <utility>
#include <CollisionManager.h>
#include "SceneManager.h"

namespace engine {



static engine::Math sMath;

namespace {
animationInterpolation::EasingType ToEasingType(Camera::OverrideEasing easing) {
    // カメラ専用の設定値を共通の補間種別へ写す。
    switch (easing) {
    case Camera::OverrideEasing::kEaseIn:
        return animationInterpolation::EasingType::kEaseIn;

    case Camera::OverrideEasing::kEaseOut:
        return animationInterpolation::EasingType::kEaseOut;

    case Camera::OverrideEasing::kEaseInOut:
        return animationInterpolation::EasingType::kEaseInOut;

    case Camera::OverrideEasing::kSmootherStep:
        return animationInterpolation::EasingType::kSmootherStep;

    case Camera::OverrideEasing::kLinear:
    default:
        return animationInterpolation::EasingType::kLinear;
    }
}

engine::Vector3 GetObjectForward(engine::Object3D* object) {
    // ワールド変換から前方向を取り出し、縮退した場合は基準方向へ戻す。
    if (!object) {
        return { 0.0f, 0.0f, 1.0f };
    }

    engine::Vector3 forward = engine::Math::TransformNormal({ 0.0f, 0.0f, 1.0f }, object->GetWorldMatrix());
    const float length = std::sqrt(forward.x * forward.x + forward.y * forward.y + forward.z * forward.z);

    if (length <= 0.0001f) {
        return { 0.0f, 0.0f, 1.0f };
    }

    return forward / length;
}

// 親がある対象はワールド位置を使う。親なしでは最新の平行移動値を使い、対象なしは原点とする。
engine::Vector3 GetCurrentObjectPosition(const engine::Object3D* object) {
    if (!object) {
        return { 0.0f, 0.0f, 0.0f };
    }
    return object->GetParent() ? object->GetWorldPosition() : object->GetTranslate();
}
// 球を細かく進める前に移動範囲の候補を一度だけ絞る。装飾の多いステージでも
// 各サンプルで全地形の形状計算と文字列判定を繰り返さない。
engine::RaycastHit CameraSphereCast(const engine::Vector3& start, float radius,
    const engine::Vector3& direction, float distance, engine::PhysicsQueryFilter filter) {
    // 正規化済みの進行方向に移動距離を掛け、始点と終点を半径分だけ広げたAabbを作ります。
    const auto end = start + direction * distance;
    const engine::Vector3 low{(std::min)(start.x, end.x) - radius,
        (std::min)(start.y, end.y) - radius, (std::min)(start.z, end.z) - radius};
    const engine::Vector3 high{(std::max)(start.x, end.x) + radius,
        (std::max)(start.y, end.y) + radius, (std::max)(start.z, end.z) + radius};
    std::unordered_set<const engine::Object3D*> candidates;
    auto* collisions = engine::CollisionManager::GetInstance();
    // 自身、判定のない物体、カテゴリ違い、個別除外を省き、球が通る箱と重なる物体だけ残す。
    for (const auto* object : collisions->GetObjects()) {
        if (!object || object == filter.ignoredObject || !object->GetCollider() ||
            !(object->GetCollisionAttribute() & filter.mask) ||
            (filter.acceptsObject && !filter.acceptsObject(object))) continue;
        const auto box = object->GetAabb();
        if (box.max.x >= low.x && box.min.x <= high.x && box.max.y >= low.y &&
            box.min.y <= high.y && box.max.z >= low.z && box.min.z <= high.z)
            candidates.insert(object);
    }
    // 候補が無ければ球の詳細検査を省き、元の距離を非衝突結果として返す。
    if (candidates.empty()) { engine::RaycastHit hit; hit.distance = distance; return hit; }
    filter.acceptsObject = [&candidates](const engine::Object3D* object) { return candidates.contains(object); };
    return collisions->SphereCast(start, radius, direction, distance, filter);
}

engine::PhysicsQueryFilter MakeCameraObstacleFilter(engine::Object3D* subject) {
    engine::PhysicsQueryFilter filter;
    filter.mask = engine::collisionCategories::Get("ground");
    filter.ignoredObject = subject;
    filter.includeTriggers = true;
    const auto* sceneManager = engine::SceneManager::GetInstance();
    // エディターで別の実行クラスからstageSelectを開いた場合も同じ条件にする。
    const bool isStageSelect = sceneManager->GetCurrentSceneName() == "SELECT" ||
        sceneManager->GetActiveSceneLoadContext().sceneAssetId == "stageSelect";
    filter.acceptsObject = [isStageSelect, subject](const engine::Object3D* object) {
        // マスクが無効な物体と、追従対象またはプレイヤーの階層は遮蔽物から外す。
        if (object->GetCollisionMask() == 0)
            return false;
        for (const auto* current = object; current; current = current->GetParent()) {
            if (current == subject || current->GetClassName() == "Player" ||
                current->GetName().find("Player") != std::string::npos)
                return false;
        }
        // 通行止め用の障壁はカメラだけ通し、プレイヤーや弾の判定を変えない。
        if (object->GetGimmickType() == "PrismBarrier")
            return false;
        // ステージ選択では、不可視の当たり判定箱で視点が押し戻されないようにする。
        return !(isStageSelect && object->GetClassName() == "InvisibleBox");
    };
    return filter;
}

}

float Camera::RecoverCollisionDistance(float previous, float safeDistance, float frameDeltaTime, float seconds) {
    // 前回値が無効か安全距離が縮んだ場合は、現在の安全距離へ直ちに寄せる。
    if (previous < 0.0f || safeDistance <= previous) return safeDistance;
    // カメラが壁へ近づく側は即座に縮め、安全距離へ離れる側だけ経過秒と復帰時定数で滑らかに戻します。
    const float alpha = 1.0f - std::exp(-std::clamp(frameDeltaTime, 0.0f, 0.1f) / (std::max)(seconds, 0.01f));
    return previous + (safeDistance - previous) * alpha;
}

// 固定視点の位置とラジアン単位の向きを次のカメラ更新用に保存する。
void Camera::ConfigFixedPoint(const engine::Vector3& position, const engine::Vector3& angle) {
    fixedPointPos_ = position;
    fixedPointAngle_ = angle;
}

// 縦画角をラジアンで即時設定し、進行中の画角補間を止める。
void Camera::SetFovY(float fov) {
    fovY_ = fov;
    fovBlendActive_ = false;
}

void Camera::BlendFovY(float targetFov, float duration, OverrideEasing easing) {
    // 進行中の補間を含む現在値からつなぎ、Camera Objectの切替時に画角が跳ねないようにする。
    // 補間時間が正でなければ、次のフレームを待たずに画角を設定する。
    if (duration <= 0.0f) {
        SetFovY(targetFov);
        return;
    }
    fovBlendStart_ = regionProjectionActive_ ? renderedProjection_.x : fovY_;
    fovBlendTarget_ = targetFov;
    fovBlendElapsed_ = 0.0f;
    fovBlendDuration_ = duration;
    fovBlendEasing_ = easing;
    fovBlendActive_ = true;
}

engine::Vector3 Camera::ResolveRelativeEye(const engine::Object3D& origin, const engine::Object3D& reference,
                                           const engine::Vector3& offset) {
    const engine::Vector3 base = GetCurrentObjectPosition(&origin);
    const engine::Vector3 toward = GetCurrentObjectPosition(&reference) - base;
    const float horizontal = std::sqrt(toward.x * toward.x + toward.z * toward.z);
    const engine::Vector3 forward = horizontal > 0.0001f
        ? engine::Vector3{ toward.x / horizontal, 0.0f, toward.z / horizontal }
        : engine::Vector3{ 0.0f, 0.0f, 1.0f };
    // 基準から参照先への水平向きで前後・左右を決めます。高さオフセットはワールドのY軸に沿って足します。
    const engine::Vector3 right = { forward.z, 0.0f, -forward.x };
    return base + right * offset.x + engine::Vector3{ 0.0f, offset.y, 0.0f } + forward * offset.z;
}

void Camera::UpdateProjectionMatrix() {

    static engine::Math sMath;

    // 縦画角はラジアン、クリップ面はカメラからの距離です。横画角は縦画角と画面の縦横比から決まります。
    // 現在のパラメータを使ってプロジェクション行列を再計算
    projectionMatrix_ = sMath.MakePerspectiveFovMatrix(fovY_, aspectRatio_, nearClip_, farClip_);
    RefreshDerivedMatrices();
}

void Camera::RefreshDerivedMatrices() {
    // 可視判定と逆投影に使う派生値を、定数バッファへ書く元の行列と同時に更新する。
    viewProjectionMatrix_ = sMath.Multiply(viewMatrix_, projectionMatrix_);
    inverseViewProjectionMatrix_ = sMath.Inverse(viewProjectionMatrix_);
    frustum_ = sMath.ExtractFrustumPlanes(viewProjectionMatrix_);

    // 定数バッファのマッピング後は、GPUへ渡すビュー・投影も同時に同期する。
    if (constMap_) {
        constMap_->view = viewMatrix_;
        constMap_->projection = projectionMatrix_;
    }
}

void Camera::SetLookAtPreviewView(const engine::Vector3& eye, const engine::Vector3& target, float aspectRatio) {
    // EyeとTargetが重なる場合は正面を仮の注視方向にし、逆行列の計算を安定させる。
    engine::Math sMath;

    engine::Vector3 safeTarget = target;
    engine::Vector3 forward = safeTarget - eye;

    if (sMath.Length(forward) < 0.0001f) {
        safeTarget = eye + engine::Vector3{ 0.0f, 0.0f, 1.0f };
        forward = safeTarget - eye;
    }

    SetEye(eye);
    target_ = safeTarget;
    up_ = { 0.0f, 1.0f, 0.0f };
    aspectRatio_ = aspectRatio;
    followObject_ = nullptr;
    hasFollowHeight_ = false;
    followTargetGrounded_ = true;
    targetObject_ = nullptr;
    followMode_ = FollowMode::kFixedPoint;
    smoothEye_ = eye_;
    smoothTarget_ = target_;
    fixedPointPos_ = eye_;

    viewMatrix_ = sMath.MakeLookAtMatrix(eye_, target_, up_);
    projectionMatrix_ = sMath.MakePerspectiveFovMatrix(fovY_, aspectRatio_, nearClip_, farClip_);
    RefreshDerivedMatrices();
}

void Camera::ApplyReplayView(
    const engine::Vector3& eye,
    const engine::Vector3& target,
    const engine::Vector3& rotation,
    float fovY,
    float nearClip,
    float farClip) {
    // 記録フレームの姿勢とレンズを復元する。視点と注視点が重なるときは正面を仮に設定する。
    engine::Vector3 safeTarget = target;

    if (sMath.Length(safeTarget - eye) < 0.0001f) {
        safeTarget = eye + engine::Vector3{ 0.0f, 0.0f, 1.0f };
    }

    SetEye(eye);
    target_ = safeTarget;
    rotation_ = rotation;
    // 保存フレームの画角を使う。クリップ面の前後関係だけは描画可能な範囲へ戻す。
    fovY_ = fovY;
    nearClip_ = (std::max)(nearClip, 0.001f);
    farClip_ = (std::max)(farClip, nearClip_ + 0.01f);
    smoothEye_ = eye_;
    smoothTarget_ = target_;
    viewMatrix_ = sMath.MakeLookAtMatrix(eye_, target_, up_);
    projectionMatrix_ = sMath.MakePerspectiveFovMatrix(fovY_, aspectRatio_, nearClip_, farClip_);
    RefreshDerivedMatrices();
}

// 視点を固定する。固定に入るときは追従の途中値も現在の視点に揃える。
void Camera::SetFreezeEye(bool freeze) {
    isEyeFrozen_ = freeze;

    // 現在表示している視点を基準に取り込んでから引き補助を消し、固定する瞬間の位置飛びを防ぐ。
    if (freeze) {
        target_ = GetTargetPoint();
        SetEye(GetEye());
        smoothEye_ = eye_;
    }
}

void Camera::SetAimCameraSuppressed(bool suppressed) {
    // 抑制状態が変わらないフレームでは、追従補間の履歴をリセットしない。
    if (isAimCameraSuppressed_ == suppressed) {
        return;
    }

    isAimCameraSuppressed_ = suppressed;

    // 右クリック視点の途中座標を次の状態へ持ち越さず、そのフレームの正しい視点へ戻します。
    isCameraInitialized_ = false;
}

void Camera::Initialize() {
    // デフォルトの視点、注視点、上方向を設定
    SetEye({ 0.0f, 5.0f, -20.0f });
    target_ = { 0.0f, 0.0f, 0.0f };
    up_ = { 0.0f, 1.0f, 0.0f };
    rotation_ = { 0.0f, 0.0f, 0.0f }; // 回転も初期化

    // 固定カメラの初期オフセットにも既定視点を使う。
    fixedOffset_ = eye_;

    // アスペクト比をウィンドウサイズから計算
    aspectRatio_ = (float)WinApp::GetClientWidth() / WinApp::GetClientHeight();

    // デフォルトのカメラモードを Aimable に設定
    followMode_ = FollowMode::kAimable;

    // Aimable のデフォルト距離を設定
    distance_ = 10.0f;

    isInputEnabled_ = true;
    ResetGuidedPeek();

    // 定数バッファ作成
    constBuffer_ = engine::DirectXCommon::GetInstance()->CreateBufferResource(sizeof(CameraVP));
    constBuffer_->Map(0, nullptr, reinterpret_cast<void**>(&constMap_));

    viewMatrix_ = sMath.MakeLookAtMatrix(eye_, target_, up_);
    projectionMatrix_ = sMath.MakePerspectiveFovMatrix(fovY_, aspectRatio_, nearClip_, farClip_);
    RefreshDerivedMatrices();
}


void Camera::ConfigureGameplayStyle(GameplayStyle style, ObstacleResponse obstacles,
    float yawLimitDegrees, float pitchLimitDegrees, float returnResponse, float fov) {
    // 設定された度数の角度と追従応答を検証します。モード変更時は前の追従・衝突履歴も破棄します。
    const auto finiteClamp = [](float v, float fallback, float lo, float hi) {
        return std::isfinite(v) ? std::clamp(v, lo, hi) : fallback;
    };
    if (style != gameplayStyle_) {
        // ガイドへ入るときに自由視点の画角を控え、自由視点へ戻るときに復元する。
        if (style == GameplayStyle::kGuided) freeStyleFov_ = fovY_;
        else SetFovY(freeStyleFov_);
        ResetGuidedPeek();
        guidedLookOffset_ = {}; guidedInputThisFrame_ = false; guidedFocusInitialized_ = false;
        collisionDistance_ = -1.0f; hasRegionSafeEye_ = false;
    }
    gameplayStyle_ = style; obstacleResponse_ = obstacles;
    const float radians = std::numbers::pi_v<float> / 180.0f;
    guidedYawLimit_ = finiteClamp(yawLimitDegrees, 10, 0, 30) * radians;
    guidedPitchLimit_ = finiteClamp(pitchLimitDegrees, 5, 0, 15) * radians;
    guidedReturnResponse_ = finiteClamp(returnResponse, 5, 0.5f, 20);
    guidedLookOffset_.x = std::clamp(guidedLookOffset_.x, -guidedYawLimit_, guidedYawLimit_);
    guidedLookOffset_.y = std::clamp(guidedLookOffset_.y, -guidedPitchLimit_, guidedPitchLimit_);
    // 演出中や復帰中の画角補間は、通常構図の設定で中断しない。
    if (IsGuidedGameplay() && !isOverridden_ && !fovBlendActive_)
        SetFovY(finiteClamp(fov, 0.65f, 0.35f, 1.2f));
}

// 副操作を押しており、抑制されていない非Playerの追従対象でロックオン外の場合にエイム視点を使う。
bool Camera::IsFollowAimInputActive() const {
    return followObject_ && inputManager_ && inputManager_->IsActionPressed("SecondaryAction") &&
        !isAimCameraSuppressed_ && followObject_->GetClassName() != "Player" && followMode_ != FollowMode::kLockOn;
}

engine::Vector3 Camera::UpdateFollowReferencePosition() {
    // 追従対象を失ったら、その対象で保持した足場の高さを破棄する。
    if (!followObject_) {
        hasFollowHeight_ = false;
        return engine::Vector3::kZero;
    }
    auto position = followObject_->GetWorldPosition();
    const bool stabilize = stabilizeJumpHeight_ && !IsFollowAimInputActive() &&
        (followMode_ == FollowMode::kAimable || followMode_ == FollowMode::kFixed || followMode_ == FollowMode::kLockOn);
    // 初回、安定化の対象外、または接地中は、現在の高さを新しい基準にする。
    if (!hasFollowHeight_ || !stabilize || followTargetGrounded_) {
        // 接地した足場の高さは、区画を判定する前に更新する。
        followHeight_ = position.y;
    } else {
        // 落下と特殊な高い上昇は従来どおり追い、通常のジャンプだけ高さを保つ。
        followHeight_ = std::clamp(followHeight_, position.y - jumpHeightAllowance_, position.y);
    }
    hasFollowHeight_ = true;
    // 高さの安定化中だけ、返す位置のYを足場基準へ置き換える。
    if (stabilize) position.y = followHeight_;
    return position;
}

// ガイド視点の先読み距離、画面に対する追従余白、補間の応答を設定する。
void Camera::ConfigureGuidedFraming(float lookAhead, float width, float height, float response) {
    auto valid = [](float v, float fallback, float lo, float hi) {
        return std::isfinite(v) ? std::clamp(v, lo, hi) : fallback;
    };
    guidedLookAhead_ = valid(lookAhead, 6, 0, 15);
    guidedDeadZoneWidth_ = valid(width, .1f, 0, .3f);
    guidedDeadZoneHeight_ = valid(height, .1f, 0, .3f);
    guidedFramingResponse_ = valid(response, 3, .5f, 15);
}

// ガイド用に水平面の前後・左右軸を作り、余白を超えた移動から先読み注視点を求める。
engine::Vector3 Camera::UpdateGuidedFocus(const engine::Vector3& subject, float frameDeltaTime) {
    const float yaw = aimAngle_.y * std::numbers::pi_v<float> / 180.0f;
    const engine::Vector3 forward{std::sin(yaw),0,std::cos(yaw)};
    const engine::Vector3 right{forward.z,0,-forward.x};
    auto movement = subject - guidedPreviousSubject_; movement.y = 0;
    // 対象変更やワープでは、古い位置からの巨大な先読みを持ち越さない。
    if (!guidedFocusInitialized_ || engine::Math::Length(movement) > 30.0f) {
        guidedFocusInitialized_ = true; guidedFocusAnchor_ = subject;
        guidedVelocity_ = {}; guidedLeadOffset_ = {}; guidedLastDirection_ = forward;
        movement = {};
    }
    guidedPreviousSubject_ = subject;
    const float alpha = 1.0f - std::exp(-guidedFramingResponse_ * frameDeltaTime);
    // 画角と距離から画面内の余白を地面上の距離へ換算する。
    // 距離×tan(縦画角/2)が画面の半分に相当し、横幅にはさらに画面の縦横比を掛けます。
    const float halfHeight = (std::max)(std::abs(aimDistance_),1.0f) * std::tan(std::clamp(fovY_,.1f,1.5f) * .5f);
    const float width = halfHeight * (std::max)(std::abs(aspectRatio_),.1f) * guidedDeadZoneWidth_;
    const float pitch = std::clamp(aimAngle_.x,20.0f,65.0f) * std::numbers::pi_v<float> / 180.0f;
    const float depth = halfHeight / (std::max)(std::sin(pitch),.2f) * guidedDeadZoneHeight_;
    const auto previousAnchor = guidedFocusAnchor_;
    const auto delta = subject - guidedFocusAnchor_;
    const float x = delta.x*right.x + delta.z*right.z;
    const float z = delta.x*forward.x + delta.z*forward.z;
    // 余白の内側は固定し、越えた分だけ基準点を移す。
    guidedFocusAnchor_ = guidedFocusAnchor_ + right*(x-std::clamp(x,-width,width)) + forward*(z-std::clamp(z,-depth,depth));
    guidedFocusAnchor_.y = subject.y;
    // 余白内の足踏みは先読みの向きにも伝えず、画面の小刻みな往復を抑える。
    movement = guidedFocusAnchor_ - previousAnchor; movement.y = 0;
    // 基準点の変位を経過秒で割り、先読み方向の速度をワールド単位毎秒で推定します。
    auto velocity = frameDeltaTime > .00001f ? movement*(1.0f/frameDeltaTime) : engine::Vector3{};
    const float measuredSpeed = engine::Math::Length(velocity);
    // 推定速度が大きすぎる場合は、短いフレームの変位で先読みが急に振れないように抑える。
    if (measuredSpeed > 20) velocity = velocity*(20.0f/measuredSpeed);
    guidedVelocity_ = guidedVelocity_ + (velocity-guidedVelocity_)*alpha;
    const float speed = engine::Math::Length(guidedVelocity_);
    // 顔の向きや短い足踏みで反転させず、実際の移動から進む方向を求める。
    if (speed > 1.5f) guidedLastDirection_ = guidedVelocity_*(1.0f/speed);
    const auto desiredLead = guidedLastDirection_ * (guidedLookAhead_*(.5f+.5f*std::clamp(speed/6.0f,0.0f,1.0f)));
    guidedLeadOffset_ = guidedLeadOffset_ + (desiredLead-guidedLeadOffset_)*alpha;
    return guidedFocusAnchor_ + guidedLeadOffset_;
}

// ボス構図の調整値を有限で使用可能な範囲に揃え、最大距離を最小距離以上にする。
void Camera::BossFramingSettings::Validate() {
    auto valid = [](float v, float fallback, float lo, float hi) {
        return std::clamp(std::isfinite(v) ? v : fallback, lo, hi);
    };
    minDistance = valid(minDistance, 22, 8, 60);
    maxDistance = valid(maxDistance, 40, minDistance, 80);
    height = valid(height, 2.2f, 0, 10);
    pitch = valid(pitch, 25, 20, 50);
    fov = valid(fov, .75f, .45f, 1.1f);
    targetWeight = valid(targetWeight, .35f, 0, .5f);
    turnSpeed = valid(turnSpeed, 60, 10, 120);
    response = valid(response, 2.5f, .5f, 8);
}

void Camera::ConfigureBossFraming(const BossFramingSettings& settings, const engine::Object3D* boss) {
    bossFraming_ = settings;
    bossFraming_.Validate();
    // 対象が外れたら前の回避経路を無効にする。対象ありなら衝突形状と見た目の両方を画角に収める。
    const bool active = boss && bossFraming_.enabled;
    if (!active) { bossFramingInitialized_ = false; bossHasSafeEye_ = false; }
    bossFramingActive_ = active;
    if (active) {
        bossPosition_ = boss->GetWorldPosition();
        const auto bounds = boss->GetAabb();
        const auto visual = boss->GetModelWorldAabb();
        bossBoundsMin_ = {(std::min)(bounds.min.x, visual.min.x), (std::min)(bounds.min.y, visual.min.y), (std::min)(bounds.min.z, visual.min.z)};
        bossBoundsMax_ = {(std::max)(bounds.max.x, visual.max.x), (std::max)(bounds.max.y, visual.max.y), (std::max)(bounds.max.z, visual.max.z)};
    }
}

void Camera::UpdateBossFraming(const engine::Vector3& player, float dt,
    engine::Vector3& focus, engine::Vector3& eye) {
    // ボスとプレイヤーを画角内に収める距離・向きを決め、必要なら障害物を避ける候補から視点を選ぶ。
    const float radians = std::numbers::pi_v<float> / 180.0f;
    auto toBoss = bossPosition_ - player;
    toBoss.y = 0;
    const float separation = engine::Math::Length(toBoss);
    if (!bossFramingInitialized_) {
        // 演出の出口の向きから旋回を始め、切替時に背面へ飛ばない。
        const auto forward = target_ - eye_;
        bossYaw_ = std::atan2(forward.x, forward.z);
        bossDistance_ = bossFraming_.minDistance;
        bossViewYaw_ = bossYaw_; bossAvoidanceYaw_ = bossYaw_;
        bossAvoidanceActive_ = false; bossAvoidanceBlend_ = 0.0f; bossClearTime_ = 0.0f;
        bossHasSafeEye_ = false;
        bossFramingInitialized_ = true;
    }
    const float alpha = 1.0f - std::exp(-bossFraming_.response * dt);
    // 近距離の交差と小さな左右移動では旋回せず、追従方向の反転を抑える。
    if (separation > 4.0f) {
        const float desiredYaw = std::atan2(toBoss.x, toBoss.z);
        float delta = std::remainder(desiredYaw - bossYaw_, 2.0f * std::numbers::pi_v<float>);
        const float deadZone = 8.0f * radians;
        delta -= std::clamp(delta, -deadZone, deadZone);
        const float limit = bossFraming_.turnSpeed * radians * dt;
        bossYaw_ = std::remainder(bossYaw_ + std::clamp(delta * alpha, -limit, limit),
            2.0f * std::numbers::pi_v<float>);
    }
    // 遠いボスへ注視点まで連れ去られないよう、プレイヤーからの移動量を制限する。
    const float offset = (std::min)(separation * bossFraming_.targetWeight, 4.0f);
    focus = player + engine::Vector3{0, bossFraming_.height, 0};
    // 水平面で二体が重なるときは、距離で割らずプレイヤー上方を注視する。
    if (separation > .001f) focus = focus + toBoss * (offset / separation);
    const float pitch = bossFraming_.pitch * radians + guidedLookOffset_.y;
    const float normalYaw = bossYaw_ + guidedLookOffset_.x;
    const auto normalFocus = focus;
    // 最終的な押し戻しと同じ高さから判定し、回避候補だけが壁を見落とす差をなくす。
    const auto rayStart = player + engine::Vector3{0, aimHeight_, 0};
    const auto middle = player + engine::Vector3{0, bossFraming_.height, 0} + toBoss * .5f;
    const auto directionFor = [pitch](float angle) {
        return engine::Vector3{std::sin(angle)*std::cos(pitch), -std::sin(pitch), std::cos(angle)*std::cos(pitch)};
    };
    auto filter = MakeCameraObstacleFilter(followObject_);
    filter.refineSphereCastHit = true;
    const auto clearance = [&](const engine::Vector3& candidate) {
        const auto ray = candidate - rayStart;
        const float length = engine::Math::Length(ray);
        // 視点までの距離がほぼゼロなら、回避候補として有効な空間が無いと扱う。
        if (length < .01f) return 0.0f;
        const auto hit = CameraSphereCast(rayStart, visibilitySettings_.collisionRadius,
            ray * (1.0f / length), length, filter);
        return hit.isHit ? hit.distance / length : 1.0f;
    };
    const auto dot = [](const engine::Vector3& a, const engine::Vector3& b) { return a.x*b.x+a.y*b.y+a.z*b.z; };
    const float tanY = std::tan(bossFraming_.fov * .5f) * .8f;
    const float tanX = tanY * (std::max)(aspectRatio_, .1f);
    // 視点の前後・左右・上下へ頂点を投影し、プレイヤーとボス全体が余白内に入る距離の最大値を探します。
    const auto fitDistance = [&](float angle, const engine::Vector3& center) {
        const auto forward = directionFor(angle);
        const engine::Vector3 right{std::cos(angle), 0, -std::sin(angle)};
        const engine::Vector3 up{std::sin(angle)*std::sin(pitch), std::cos(pitch), std::cos(angle)*std::sin(pitch)};
        float required = bossFraming_.minDistance;
        const auto fit = [&](const engine::Vector3& point) {
            const auto relative = point - center;
            const float vertical = dot(relative, up);
            required = (std::max)(required, (std::max)(std::abs(dot(relative,right))/tanX,
                std::abs(vertical)/(tanY*(vertical > 0 ? .75f : 1.0f))) - dot(relative,forward));
        };
        fit(player); fit(player + engine::Vector3{0, 3, 0});
        for (std::int32_t corner = 0; corner < 8; ++corner)
            fit({(corner&1)?bossBoundsMax_.x:bossBoundsMin_.x,
                (corner&2)?bossBoundsMax_.y:bossBoundsMin_.y,
                (corner&4)?bossBoundsMax_.z:bossBoundsMin_.z});
        return required;
    };
    // 障害物で距離を縮める設定のときだけ、安全な回り込みを探す。
    if (obstacleResponse_ == ObstacleResponse::kShortenDistance) {
        const auto normalEye = normalFocus - directionFor(normalYaw)*bossDistance_;
        const bool normalClear = clearance(normalEye) >= .98f;
        if (bossAvoidanceActive_) {
            // 一瞬だけ壁が外れたフレームでは解除せず、安全な状態が続いてから戻す。
            bossClearTime_ = normalClear ? bossClearTime_ + dt : 0.0f;
            if (bossClearTime_ >= .6f) bossAvoidanceActive_ = false;
        }
        // 選択済みの方向が安全な間は保持し、候補の点数差による左右の往復を防ぐ。
        const bool heldClear = bossAvoidanceActive_ &&
            clearance(middle - directionFor(bossAvoidanceYaw_)*bossFraming_.maxDistance) >= .95f;
        const float heldOverflow = bossAvoidanceActive_ ?
            (std::max)(0.0f, fitDistance(bossAvoidanceYaw_, middle)-bossFraming_.maxDistance) : 0.0f;
        // 移動したボスが大きく見切れる場合も見直すが、微小な構図差では方向を変えない。
        const bool needsFraming = bossAvoidanceActive_ && heldClear && heldOverflow > 2.0f;
        // 通常構図が塞がった、保持中の回避方向が塞がった、または回避先で大きく見切れた場合に候補を探す。
        if ((!bossAvoidanceActive_ && !normalClear) || (bossAvoidanceActive_ && !heldClear) || needsFraming) {
            float bestScore = -1.0e30f;
            bool found = false;
            float selected = bossAvoidanceYaw_;
            for (float side : {0.0f, -30.0f, 30.0f, -60.0f, 60.0f, -90.0f, 90.0f, -120.0f, 120.0f, -150.0f, 150.0f, 180.0f}) {
                const float candidateYaw = normalYaw + side*radians;
                const auto candidate = middle - directionFor(candidateYaw)*bossFraming_.maxDistance;
                // 候補位置が塞がる場合は除外し、構図だけを見直す場合は見切れが十分改善する候補に絞る。
                if (clearance(candidate) < .95f) continue;
                const float overflow = (std::max)(0.0f, fitDistance(candidateYaw, middle)-bossFraming_.maxDistance);
                if (needsFraming && overflow >= heldOverflow-1.0f) continue;
                const float shortest = std::remainder(candidateYaw-bossViewYaw_, 2.0f*std::numbers::pi_v<float>);
                // 終点だけでなく旋回途中も検査し、壁を横切る近道より安全な回り込みを選ぶ。
                for (const float arc : {shortest, shortest + (shortest >= 0 ? -1.0f : 1.0f)*2.0f*std::numbers::pi_v<float>}) {
                    // 候補の旋回経路を最大15度刻みで調べ、途中に現れる障害物も評価します。
                    const std::int32_t steps = (std::max)(1, static_cast<std::int32_t>(std::ceil(std::abs(arc)/(15.0f*radians))));
                    float worstClearance = 1.0f;
                    for (std::int32_t step = 1; step <= steps; ++step) {
                        const float angle = bossViewYaw_ + arc*static_cast<float>(step)/steps;
                        worstClearance = (std::min)(worstClearance,
                            clearance(middle-directionFor(angle)*bossFraming_.maxDistance));
                    }
                    // 見切れを少し減らすためだけの大旋回は避け、現在の安全な視点を優先する。
                    if (needsFraming && (std::abs(arc) > 90.0f*radians || worstClearance < .95f)) continue;
                    // 見切れる距離、回転角、経路で最も障害物に近づいた量の三つを罰点にします。
                    const float score = -overflow*10.0f - std::abs(arc)*5.0f - (1.0f-worstClearance)*200.0f;
                    // 経路の罰点が最も小さい候補を記録し、最後に一つでも見つかったら回避先として確定する。
                    if (score > bestScore) {bestScore=score;selected=bossViewYaw_+arc;found=true;}
                }
            }
            if (found) {bossAvoidanceYaw_=selected;bossAvoidanceActive_=true;bossClearTime_=0.0f;}
        }
    } else {
        bossAvoidanceActive_ = false;
        bossClearTime_ = 0.0f;
    }
    // 回避先へ直接配置せず、通常追従と同じ速度上限で旋回する。解除時もこの経路で戻る。
    const float desiredYaw = bossAvoidanceActive_ ? bossAvoidanceYaw_ : normalYaw;
    const float delta = bossAvoidanceActive_ ? desiredYaw-bossViewYaw_ :
        std::remainder(desiredYaw-bossViewYaw_, 2.0f*std::numbers::pi_v<float>);
    const float turnLimit = bossFraming_.turnSpeed*radians*dt;
    bossViewYaw_ += std::clamp(delta*alpha, -turnLimit, turnLimit);
    const float desiredBlend = bossAvoidanceActive_ ? 1.0f : 0.0f;
    bossAvoidanceBlend_ += std::clamp((desiredBlend-bossAvoidanceBlend_)*alpha, -.8f*dt, .8f*dt);
    focus = normalFocus + (middle-normalFocus)*bossAvoidanceBlend_;
    const float required = fitDistance(bossViewYaw_, focus);
    const float desiredDistance = std::clamp((std::max)(required,
        bossFraming_.minDistance+(bossFraming_.maxDistance-bossFraming_.minDistance)*bossAvoidanceBlend_),
        bossFraming_.minDistance,bossFraming_.maxDistance);
    // 必要距離が現在値から十分離れたときだけ補間し、微小な画角の伸縮を抑える。
    if (std::abs(desiredDistance-bossDistance_) > .5f)
        bossDistance_ += (desiredDistance-bossDistance_)*alpha;
    bossDistance_ = std::clamp(bossDistance_,bossFraming_.minDistance,bossFraming_.maxDistance);
    rotation_ = {pitch,bossViewYaw_,0};
    eye = focus-directionFor(bossViewYaw_)*bossDistance_;


}

void Camera::Update(float deltaTime) {
    // 演出レイヤーの進行だけは大きなフレーム落ちを抑え、通常追従の補間は実経過時間で計算する。
    const float frameDelta = std::clamp(deltaTime, 0.0f, 0.1f);
    // 入力を離した時だけ補助角度を減衰させる。基準角度自体を回し続けない。
    if (IsGuidedGameplay()) {
        if (!guidedInputThisFrame_ || !isInputEnabled_) {
            const float retention = std::exp(-guidedReturnResponse_ * frameDelta);
            guidedLookOffset_.x *= retention; guidedLookOffset_.y *= retention;
        }
        const float radians = std::numbers::pi_v<float> / 180.0f;
        rotation_ = {std::clamp(aimAngle_.x, 20.0f, 65.0f) * radians + guidedLookOffset_.y,
            aimAngle_.y * radians + guidedLookOffset_.x, 0.0f};
    }
    // 補助入力の有無を次フレームへ持ち越さず、進行中の縦画角補間をレンズ計算に先立って更新する。
    guidedInputThisFrame_ = false;
    if (fovBlendActive_) {
        fovBlendElapsed_ = (std::min)(fovBlendElapsed_ + frameDelta, fovBlendDuration_);
        const float rate = animationInterpolation::ApplyEasing(
            fovBlendElapsed_ / fovBlendDuration_, ToEasingType(fovBlendEasing_));
        fovY_ = fovBlendStart_ + (fovBlendTarget_ - fovBlendStart_) * rate;
        if (fovBlendElapsed_ >= fovBlendDuration_) {
            fovBlendActive_ = false;
        }
    }
    auto lerpVec3 = [](const engine::Vector3& a, const engine::Vector3& b, float t) {
        return engine::Vector3{ a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t };
        };

    // 誘導カメラではロックオン中も通常追従を進め、引き補助は領域を合成した後に適用する。
    const auto framingMode = IsGuidedGameplay() && followMode_ == FollowMode::kLockOn
        ? FollowMode::kAimable : followMode_;

    // 自由カメラのロックオンを終えたら、以前の対象位置を移動差分へ再利用しない。
    if (!followObject_ || framingMode != FollowMode::kLockOn || !targetObject_) {
        hasLockOnPlayerPosition_ = false;
    }

    // まず追従対象から通常の視点と注視点を求め、その後に演出用Overrideを重ねる。
    if (followObject_) {
        // 区画選択と同じ基準を使い、ジャンプの途中だけ別の高さへ切り替わらないようにする。
        engine::Vector3 playerPos = UpdateFollowReferencePosition();
        const bool isAiming = IsFollowAimInputActive();

        // 回転モードは軌道中心を、その他の追従モードはプレイヤーの上方を基準に見る。
        engine::Vector3 targetPos = playerPos;
        // 誘導構図の先読みは照準先の切り替えでも継続し、エイム中は次回の初期化を予約する。
        if (IsGuidedGameplay() && !isAiming)
            targetPos = UpdateGuidedFocus(playerPos, frameDelta);
        else guidedFocusInitialized_ = false;

        if (followMode_ == FollowMode::kOrbit) {
            targetPos.x += orbitCenterOffset_.x;
            targetPos.y += orbitCenterHeight_ + orbitCenterOffset_.y;
            targetPos.z += orbitCenterOffset_.z;
        } else {
            targetPos.y += aimHeight_;
        }

        // 各モードで目標視点を作る。以下の補間と衝突回避はこの結果に共通で適用する。
        engine::Vector3 desiredEye = eye_;
        float toRad = std::numbers::pi_v<float> / 180.0f;

        // ボス構図が有効な場合は、一般の追従モードによる視点決定を置き換える。
        if (bossFramingActive_) {
            guidedFocusInitialized_ = false;
            UpdateBossFraming(playerPos, frameDelta, targetPos, desiredEye);
        } else switch (framingMode) {
        case FollowMode::kLockOn:
        {
            if (targetObject_) {
                // 敵そのものではなくプレイヤー寄りを注視し、両者の足元を画面内に残す。
                engine::Vector3 enemyPos = targetObject_->GetWorldPosition();
                engine::Vector3 playerFocus = playerPos;
                playerFocus.y += aimHeight_ * 0.5f;

                // 敵中心へ寄せすぎず、足元と進行方向を画面内へ残します。
                targetPos.x = playerFocus.x + (enemyPos.x - playerFocus.x) * 0.35f;
                targetPos.z = playerFocus.z + (enemyPos.z - playerFocus.z) * 0.35f;

                float horizontalDistance = std::sqrt((enemyPos.x - playerFocus.x) * (enemyPos.x - playerFocus.x) +
                    (enemyPos.z - playerFocus.z) * (enemyPos.z - playerFocus.z));
                float maxY = playerFocus.y + std::min(3.0f, horizontalDistance * 0.4f);
                float idealY = playerFocus.y + (enemyPos.y - playerFocus.y) * 0.25f;
                targetPos.y = std::min(idealY, maxY);

                engine::Vector3 toEnemy = enemyPos - playerPos;

                float distanceXZ = std::sqrt(toEnemy.x * toEnemy.x + toEnemy.z * toEnemy.z);
                float heightDiff = std::max(0.0f, enemyPos.y - playerPos.y);
                float heightZoom = std::min(heightDiff * 0.3f, 4.0f);

                // 近距離では二体が切れないよう後退し、遠距離でも引き幅に上限を設ける。
                float closeZoomOut = 0.0f;

                // 二体の水平距離が8未満では、接近した量に応じてカメラを後退させる。
                if (distanceXZ < 8.0f) {
                    closeZoomOut = (8.0f - distanceXZ) * 0.7f;
                }

                float zoom = std::max(0.0f, distanceXZ - 10.0f) * 0.5f;
                zoom = std::min(zoom, 25.0f);

                // 基準位置はカメラエディターのロックオン設定を使う。
                engine::Vector3 dynamicOffset = {
                    lockOnOffset_.x, lockOnOffset_.y + closeZoomOut * 0.3f,
                    lockOnOffset_.z - closeZoomOut - heightZoom };
                dynamicOffset.z -= zoom;
                dynamicOffset.y += zoom * 0.15f;

                float angleToEnemy = std::atan2(toEnemy.x, toEnemy.z);
                auto normalizeAngle = [](float a) {
                    while (a > std::numbers::pi_v<float>)
                        a -= 2.0f * std::numbers::pi_v<float>;
                    while (a < -std::numbers::pi_v<float>)
                        a += 2.0f * std::numbers::pi_v<float>;
                    return a;
                    };

                // 角度差を[-π, π]へ折り返し、回転方向が境界で反転しないようにする。
                float diff = normalizeAngle(angleToEnemy - rotation_.y);
                rotation_.y += diff * (1.0f - std::exp(-5.0f * std::max(0.0f, deltaTime)));

                engine::Matrix4x4 rotateMat = sMath.MakeRotateYMatrix(rotation_.y);
                engine::Vector3 rotatedOffset = sMath.TransformNormal(dynamicOffset, rotateMat);

                desiredEye = playerPos + rotatedOffset;
            }
            // ロックオン先を失ったときは、次のフレームを通常の回転追従モードで処理する。
            else {
                followMode_ = FollowMode::kAimable;
            }

            break;
        }

        // 入力で更新した三軸の姿勢を後方オフセットへ掛け、注視点の周囲で視点を回します。
        case FollowMode::kAimable:
        {
            engine::Matrix4x4 rotateMat = sMath.MakeRotateZMatrix(rotation_.z) * sMath.MakeRotateXMatrix(rotation_.x) * sMath.MakeRotateYMatrix(rotation_.y);
            engine::Vector3 offset = { 0.0f, 0.0f, -aimDistance_ };
            offset = sMath.TransformNormal(offset, rotateMat);
            desiredEye = targetPos + offset;
            break;
        }

        // 固定の俯角と現在のヨーを使い、注視点から指定距離に視点を置きます。
        case FollowMode::kFixed:
        {
            float currentY = rotation_.y;
            float pitch = aimAngle_.x * toRad;
            engine::Matrix4x4 rotateMat = sMath.MakeRotateXMatrix(pitch) * sMath.MakeRotateYMatrix(currentY);
            engine::Vector3 offset = { 0.0f, 0.0f, -aimDistance_ };
            offset = sMath.TransformNormal(offset, rotateMat);
            desiredEye = targetPos + offset;
            rotation_.x = pitch;
            break;
        }

        // 視点を対象のオフセット位置に置き、入力角度の前方向を注視します。
        case FollowMode::kFirstPerson:
        {
            desiredEye = playerPos + firstPersonOffset_;
            engine::Matrix4x4 rotateMatFP = sMath.MakeRotateXMatrix(rotation_.x) * sMath.MakeRotateYMatrix(rotation_.y);
            engine::Vector3 forwardFP = sMath.TransformNormal({ 0, 0, 1 }, rotateMatFP);
            targetPos = desiredEye + forwardFP;
            break;
        }

        // 水平面の円周上を更新一回ごとの角度で回り、高さは軌道中心からの固定値を足します。
        case FollowMode::kOrbit:
        {
            orbitAngle_ += orbitSpeed_;
            desiredEye.x = targetPos.x + orbitRadius_ * std::cos(orbitAngle_);
            desiredEye.z = targetPos.z + orbitRadius_ * std::sin(orbitAngle_);
            desiredEye.y = targetPos.y + orbitHeight_;
            break;
        }

        // 追従対象の位置を使わず、保存した位置とラジアン角から注視点を作ります。
        case FollowMode::kFixedPoint:
        {
            desiredEye = fixedPointPos_;
            float pitch = fixedPointAngle_.x;
            float yaw = fixedPointAngle_.y;
            engine::Vector3 forward;
            forward.x = std::sin(yaw) * std::cos(pitch);
            forward.y = -std::sin(pitch);
            forward.z = std::cos(yaw) * std::cos(pitch);

            targetPos = desiredEye + forward * 10.0f;
            break;
        }
        }

        // エイム中はモードごとの視点を一時的に頭の位置へ寄せ、視線の向きは維持する。
        if (isAiming) {
            // ここで視点と注視点の両方を置き換え、後段の補間へ渡す。
            desiredEye = playerPos + engine::Vector3{ 0.0f, aimHeight_, 0.0f };
            engine::Matrix4x4 rotateMatFP = sMath.MakeRotateXMatrix(rotation_.x) * sMath.MakeRotateYMatrix(rotation_.y);
            engine::Vector3 forwardFP = sMath.TransformNormal({ 0, 0, 1 }, rotateMatFP);
            targetPos = desiredEye + forwardFP * 10.0f;
        }

        // 急なダッシュでもプレイヤーの画面位置が遅れないよう、移動分を補間の基点へ先に加える。
        if (framingMode == FollowMode::kLockOn && targetObject_) {
            // 前フレームに位置を記録済みで視点も初期化済みなら、補間の起点に移動分を加える。
            if (hasLockOnPlayerPosition_ && isCameraInitialized_) {
                engine::Vector3 displacement = playerPos - previousLockOnPlayerPosition_;
                // 横方向の高速追従は保ち、異なる高さへ着地した時の上下移動だけは補間する。
                if (stabilizeJumpHeight_)
                    displacement.y = 0.0f;
                smoothEye_ = smoothEye_ + displacement;
                smoothTarget_ = smoothTarget_ + displacement;
            }
            previousLockOnPlayerPosition_ = playerPos;
            hasLockOnPlayerPosition_ = true;
        } else {
            hasLockOnPlayerPosition_ = false;
        }

        // 初回だけ補間せず即時配置し、それ以降は注視点と視点を別の速さで追従させる。
        if (!isCameraInitialized_) {
            smoothTarget_ = targetPos;
            smoothEye_ = desiredEye;
            target_ = smoothTarget_;
            eye_ = smoothEye_;
            isCameraInitialized_ = true;
        }
        else {
            // 60fps 時の追従率を経過秒数へ換算し、異なるフレームレートでも同じ時間で追いつく。
            const auto frameIndependentAlpha = [deltaTime](float alphaAt60Fps) {
                return 1.0f - std::pow(1.0f - alphaAt60Fps, (std::max)(0.0f, deltaTime) * 60.0f);
            };

            float targetLerpFactor = (framingMode == FollowMode::kLockOn)
                ? 1.0f - std::exp(-10.0f * (std::max)(0.0f, deltaTime)) : frameIndependentAlpha(0.2f);
            float eyeLerpFactor = (framingMode == FollowMode::kLockOn)
                ? 1.0f - std::exp(-7.0f * (std::max)(0.0f, deltaTime)) : frameIndependentAlpha(0.15f);

            // エイムへの切替中も位置を飛ばさず、視線を視点より速く追従させる。
            if (isAiming) {
                targetLerpFactor = frameIndependentAlpha(0.4f); // 視線の向きは早めに追従させる。
                eyeLerpFactor = frameIndependentAlpha(0.2f);    // カメラ位置は少し遅れて引き寄せる。
            }

            smoothTarget_ = lerpVec3(smoothTarget_, targetPos, targetLerpFactor);
            target_ = smoothTarget_;

            smoothEye_ = lerpVec3(smoothEye_, desiredEye, eyeLerpFactor);

            // 視点の固定中は補間で位置を変えず、注視点の更新だけを残す。
            if (isEyeFrozen_) {
                smoothEye_ = eye_;
            }

            eye_ = smoothEye_;
        }

        // 追従視点とプレイヤーの間に地形がある場合だけ、手前へ視点を移動する。
        if (!isEyeFrozen_) {
            // 一人称・固定視点・エイム中はこの地形補正を適用しない。
            if (followMode_ != FollowMode::kFirstPerson && followMode_ != FollowMode::kFixedPoint && !isAiming && !PreservesComposition()) {
                engine::Vector3 rayStartPos = playerPos;
                rayStartPos.y += aimHeight_;

                engine::Vector3 toSmoothEye = smoothEye_ - rayStartPos;
                float distanceValue = sMath.Length(toSmoothEye);
                engine::Vector3 direction = (distanceValue > 0.001f) ? sMath.Normalize(toSmoothEye) : engine::Vector3{ 0,0,1 };

                engine::Vector3 targetEye = smoothEye_;
                float finalDist = distanceValue;

                // 地形レイの衝突点より少し手前で止め、壁への視点のめり込みを防ぐ。
                // 視点までの距離が十分な場合に球を掃引し、衝突時は当たり点より0.2手前へ寄せる。
                if (distanceValue > 0.1f) {
                    engine::PhysicsQueryFilter filter = MakeCameraObstacleFilter(followObject_);
                    filter.refineSphereCastHit = true;
                    engine::RaycastHit hit = CameraSphereCast(
                        rayStartPos, visibilitySettings_.collisionRadius, direction, distanceValue, filter
                    );

                    if (hit.isHit) {
                        const float kEpsilon = 0.2f;
                        finalDist = std::max(0.1f, hit.distance - kEpsilon);
                        targetEye = rayStartPos + (direction * finalDist);
                    }
                }

                // 視線が下向きなら、足元より低い視点を地面限界まで引き上げる。
                float groundLimitY = playerPos.y + 0.5f;

                if (targetEye.y < groundLimitY && direction.y < -0.001f) {
                    // レイ上で足元の高さへ達する距離を、垂直方向の差と方向Y成分から求めます。
                    float distToGround = (groundLimitY - rayStartPos.y) / direction.y;

                    // 地面の下限に達する点が現在の許容区間内なら、そこより下へ引かない。
                    if (distToGround > 0.1f && distToGround < finalDist) {
                        targetEye = rayStartPos + (direction * distToGround);
                    }
                }

                // 遠ざかる側だけ遅らせる。障害物へ入る方向の補間は貫通の原因になるため行わない。
                const float safeDistance = sMath.Length(targetEye - rayStartPos);
                collisionDistance_ = RecoverCollisionDistance(collisionDistance_, safeDistance,
                    frameDelta, visibilitySettings_.recoveryTime);
                eye_ = rayStartPos + direction * collisionDistance_;
            }
            else {
                // 地形補正を適用しないモードでは、補正距離の履歴を消して補間済み視点へ戻す。
                collisionDistance_ = -1.0f;
                eye_ = smoothEye_; // 補間済み視点を使い、エイム切替時の位置飛びを避ける。
            }
        }

        // 壁の押し戻し先へ瞬間移動せず、前の安全な視点から到達できる区間だけ移動する。
        // 終点の衝突判定は上の既存処理を使い、移動途中の壁はここで追加検査する。
        if (bossFramingActive_ && !isAiming && !isEyeFrozen_ &&
            obstacleResponse_ == ObstacleResponse::kShortenDistance) {
            // 前の安全位置がある場合だけ、速度上限と掃引結果で今回の移動量を制限する。
            if (bossHasSafeEye_) {
                const auto movement = eye_ - bossPreviousSafeEye_;
                const float length = sMath.Length(movement);
                if (length > .001f) {
                    const auto direction = movement*(1.0f/length);
                    const float maxSpeed = bossFraming_.maxDistance*bossFraming_.turnSpeed*
                        std::numbers::pi_v<float>/180.0f + 10.0f;
                    float travel = (std::min)(length, maxSpeed*frameDelta);
                    auto filter = MakeCameraObstacleFilter(followObject_);
                    filter.refineSphereCastHit = true;
                    if (travel > .001f) {
                        const auto hit = CameraSphereCast(bossPreviousSafeEye_, visibilitySettings_.collisionRadius,
                            direction, travel, filter);
                        if (hit.isHit) travel = (std::max)(0.0f, hit.distance-.05f);
                    }
                    eye_ = bossPreviousSafeEye_ + direction*travel;
                }
            }
            bossPreviousSafeEye_ = eye_;
            bossHasSafeEye_ = true;
        // ボス構図や地形回避が外れたら、別の状態で使った安全位置を次回へ残さない。
        } else {
            bossHasSafeEye_ = false;
        }

        // 壁で視点だけ押し戻された場合も、自機が画面下端へ落ちないよう注視点を補正する。
        // 補間の内部状態は変えず、演出Overrideを重ねる前の通常構図にだけ適用する。
        if (bossFramingActive_ && !isAiming) {
            const auto playerCenter = followObject_->GetWorldPosition() + engine::Vector3{0, 1.5f, 0};
            const auto originalFocus = target_;
            const auto dot = [](const engine::Vector3& a, const engine::Vector3& b) { return a.x*b.x+a.y*b.y+a.z*b.z; };
            const auto fitsPlayer = [&](float blend) {
                const auto forward = sMath.Normalize(lerpVec3(originalFocus, playerCenter, blend) - eye_);
                const float horizontal = std::sqrt(forward.x*forward.x + forward.z*forward.z);
                if (horizontal < .001f) return true;
                const engine::Vector3 right{forward.z/horizontal, 0, -forward.x/horizontal};
                const engine::Vector3 up{forward.y*right.z, forward.z*right.x-forward.x*right.z, -forward.y*right.x};
                const auto relative = playerCenter - eye_;
                const float depth = dot(relative, forward);
                const float halfHeight = depth * std::tan(fovY_*.5f);
                return depth > .01f && std::abs(dot(relative, right)) <= halfHeight*aspectRatio_*.8f &&
                    std::abs(dot(relative, up)) <= halfHeight*.65f;
            };
            // 元の注視点でプレイヤーが視野の余白に収まらない場合にだけ調整する。
            if (!fitsPlayer(0.0f)) {
                float lo = 0.0f, hi = 1.0f;
                // 元の注視点をなるべく残すため、対象が収まる補間率の下限を二分探索します。
                for (std::int32_t step = 0; step < 12; ++step) {
                    const float mid = (lo + hi)*.5f;
                    if (fitsPlayer(mid)) hi = mid; else lo = mid;
                }
                target_ = lerpVec3(originalFocus, playerCenter, hi);
            }
        }

        // カメラがプレイヤーに近付いたときは本体と子オブジェクトの透明度を揃える。
        engine::Vector3 playerPosForDist = followObject_->GetWorldPosition();
        playerPosForDist.y += aimHeight_ * 0.5f;

        engine::Vector3 toPlayer = playerPosForDist - eye_;
        float camToPlayerDist = sMath.Length(toPlayer);

        // 対象の中心までの距離が1なら完全に透過し、3.5まで離れると通常の不透明さに戻ります。
        float alpha = 1.0f;

        if (camToPlayerDist < 3.5f) {
            alpha = std::max(0.0f, (camToPlayerDist - 1.0f) / 2.5f);
        }
        if (followMode_ == FollowMode::kLockOn || bossFramingActive_) {
            // 壁際で視点が押し戻されても、操作中のプレイヤーを見失わない透明度を保つ。
            alpha = (std::max)(alpha, 0.7f);
        }

        engine::Vector4 pColor = followObject_->GetColor();
        followObject_->SetColor({ pColor.x, pColor.y, pColor.z, alpha });

        // 生成済みの子にはRGBを保持したまま同じアルファを適用する。
        for (engine::Object3D* child : followObject_->GetChildren()) {
            if (child) {
                engine::Vector4 cColor = child->GetColor();
                child->SetColor({ cColor.x, cColor.y, cColor.z, alpha });
            }
        }
    }
    else if (followMode_ == FollowMode::kFixedPoint) {
        // 追従対象がない固定視点は、前回の平滑化位置も同時に更新して復帰時の跳びを防ぐ。
        engine::Vector3 desiredEye = fixedPointPos_;
        float pitch = fixedPointAngle_.x;
        float yaw = fixedPointAngle_.y;
        engine::Vector3 forward;
        forward.x = std::sin(yaw) * std::cos(pitch);
        forward.y = -std::sin(pitch);
        forward.z = std::cos(yaw) * std::cos(pitch);

        eye_ = desiredEye;
        target_ = desiredEye + forward * 10.0f;
        smoothEye_ = eye_;
        smoothTarget_ = target_;
        isCameraInitialized_ = true;
    }
    else if (followMode_ == FollowMode::kOrbit) {
        // 対象なしの軌道カメラは保存済み中心を使い、視点と注視点を別々に補間する。
        engine::Vector3 orbitTarget = fixedPointPos_;
        orbitAngle_ += orbitSpeed_;

        engine::Vector3 desiredEye;
        desiredEye.x = orbitTarget.x + orbitRadius_ * std::cos(orbitAngle_);
        desiredEye.z = orbitTarget.z + orbitRadius_ * std::sin(orbitAngle_);
        desiredEye.y = orbitTarget.y + orbitHeight_;

        // 軌道の初回は視点と注視点を直接決め、次回から追従させる。
        if (!isCameraInitialized_) {
            smoothTarget_ = orbitTarget;
            smoothEye_ = desiredEye;
            target_ = smoothTarget_;
            eye_ = smoothEye_;
            isCameraInitialized_ = true;
        }
        else {
            smoothTarget_ = lerpVec3(smoothTarget_, orbitTarget, 0.2f);
            target_ = smoothTarget_;

            smoothEye_ = lerpVec3(smoothEye_, desiredEye, 0.15f);

            if (isEyeFrozen_) {
                smoothEye_ = eye_;
            }

            eye_ = smoothEye_;
        }
    }

    // 演出カメラの位置は、通常カメラの計算が終わってから加重して重ねる。
    engine::Vector3 normalEye = eye_;
    engine::Vector3 normalTarget = target_;

    // 追従対象なしで演出が有効なら、演出直前の姿勢を通常側の補間起点にする。
    if (followObject_ == nullptr && isOverridden_) {
        normalEye = overrideStartEye_;
        normalTarget = overrideStartTarget_;
    }

    auto resolveOverridePose = [&]() {
        // 目の位置と注視点は固定座標、シーンオブジェクト追従、通常注視点への軸追従を組み合わせられる。
        engine::Vector3 desiredEye = overrideParams_.fixedEyePos;

        // 視点は基準物から参照物へ向かう相対座標、単体の物体座標、固定値の順に条件を評価する。
        if (overrideParams_.eyeSource == OverrideEyeSource::kSceneObjectRelativeToReference &&
            overrideParams_.eyeObject && overrideParams_.eyeReferenceObject) {
            desiredEye = ResolveRelativeEye(*overrideParams_.eyeObject, *overrideParams_.eyeReferenceObject,
                                            overrideParams_.eyeObjectOffset);
        }
        else if (overrideParams_.eyeSource == OverrideEyeSource::kSceneObject && overrideParams_.eyeObject) {
            desiredEye = GetCurrentObjectPosition(overrideParams_.eyeObject) + overrideParams_.eyeObjectOffset;
        }
        else {
            // 固定視点で追従に指定された軸だけ、設定時の相対位置を保って通常の注視点へ追従する。
            if (overrideParams_.trackEyeX) {
                desiredEye.x = normalTarget.x + (overrideParams_.fixedEyePos.x - overrideParams_.fixedTargetPos.x);
            }

            if (overrideParams_.trackEyeY) {
                // 対象が範囲カメラの安全判定と同じ場合は、追従で調整された高さの差だけ重ねる。
                if (regionProjectionActive_ && regionSafetySubject_ == followObject_)
                    desiredEye.y += normalTarget.y - aimHeight_ - regionSafetySubject_->GetWorldPosition().y;
                else desiredEye.y = normalTarget.y + (overrideParams_.fixedEyePos.y - overrideParams_.fixedTargetPos.y);
            }

            if (overrideParams_.trackEyeZ) {
                desiredEye.z = normalTarget.z + (overrideParams_.fixedEyePos.z - overrideParams_.fixedTargetPos.z);
            }
        }

        engine::Vector3 desiredTarget = overrideParams_.fixedTargetPos;

        // 注視点は指定物体の位置、視点物体の前方、固定座標のいずれかで決める。
        if (overrideParams_.targetSource == OverrideTargetSource::kSceneObject && overrideParams_.targetFollowObject) {
            desiredTarget = GetCurrentObjectPosition(overrideParams_.targetFollowObject) + overrideParams_.targetObjectOffset;
        }
        else if (overrideParams_.targetSource == OverrideTargetSource::kEyeObjectForward && overrideParams_.eyeObject) {
            desiredTarget = desiredEye
                + GetObjectForward(overrideParams_.eyeObject) * (std::max)(overrideParams_.eyeForwardDistance, 0.01f)
                + overrideParams_.targetObjectOffset;
        }
        else {
            // 固定注視点では有効な軸だけ通常注視点へ追従する。範囲内のYは追従高さの差だけを足す。
            if (overrideParams_.trackTargetX)
                desiredTarget.x = normalTarget.x;
            if (overrideParams_.trackTargetY) {
                if (regionProjectionActive_ && regionSafetySubject_ == followObject_)
                    desiredTarget.y += normalTarget.y - aimHeight_ - regionSafetySubject_->GetWorldPosition().y;
                else desiredTarget.y = normalTarget.y;
            }
            if (overrideParams_.trackTargetZ)
                desiredTarget.z = normalTarget.z;
        }

        // Override先も必要なら独立して平滑化し、切替直後だけ現在の目標位置で初期化する。
        if (!overrideFollowInitialized_) {
            overrideFollowEye_ = desiredEye;
            overrideFollowTarget_ = desiredTarget;
            overrideFollowInitialized_ = true;
        }

        // 視点・注視点それぞれに平滑指定がある場合だけ、前フレームから時間補間する。
        // 距離構図の視点に時刻ベースの遅れを重ねると、停止後も混合位置が動いてしまう。
        if (!UsesRegionDistanceWeight() && overrideParams_.eyeFollowMode == OverrideFollowMode::kSmooth) {
            overrideFollowEye_ = animationInterpolation::Damp(
                overrideFollowEye_, desiredEye, (std::max)(overrideParams_.eyeFollowResponse, 0.01f), frameDelta);
        }
        else {
            overrideFollowEye_ = desiredEye;
        }

        // 距離構図の注視点に時刻ベースの遅れを重ねると、停止後も混合位置が動いてしまう。
        if (!UsesRegionDistanceWeight() && overrideParams_.targetFollowMode == OverrideFollowMode::kSmooth) {
            overrideFollowTarget_ = animationInterpolation::Damp(
                overrideFollowTarget_, desiredTarget, (std::max)(overrideParams_.targetFollowResponse, 0.01f), frameDelta);
        }
        else {
            overrideFollowTarget_ = desiredTarget;
        }

        // 高さ補正も含めて求めた目標との差だけを残す。後続の見回しと壁回避は引継ぎに含めない。
        regionFollowLag_.eye = overrideFollowEye_ - desiredEye;
        regionFollowLag_.target = overrideFollowTarget_ - desiredTarget;
        return std::pair<engine::Vector3, engine::Vector3>{ overrideFollowEye_, overrideFollowTarget_ };
    };

    // 重みを増減して演出へ入る・戻る。継続時間0なら目標姿勢を直ちに適用する。
    if (isOverridden_ && UsesRegionDistanceWeight()) {
        // 通過した秒数を使わず、同じ位置なら同じ割合で現在の通常追従と領域構図を合成する。
        const auto [endEye, endTarget] = resolveOverridePose();
        overrideWeight_ = regionDistanceWeight_;
        eye_ = lerpVec3(normalEye, endEye, overrideWeight_);
        target_ = lerpVec3(normalTarget, endTarget, overrideWeight_);
        // 次の領域へ渡す追従位置を、見回し・障害物補正をまだ適用していない段階で保存する。
        overrideFollowEye_ = eye_;
        overrideFollowTarget_ = target_;
        SyncRotationToCurrentView();
    } else if (overrideDuration_ > 0.0f) {
        if (isOverridden_) {
            overrideTimer_ += frameDelta;
        }
        else {
            overrideTimer_ -= frameDelta;
        }

        overrideTimer_ = std::max(0.0f, std::min(overrideTimer_, overrideDuration_));
        float t = overrideTimer_ / overrideDuration_;
        overrideWeight_ = animationInterpolation::ApplyEasing(t, ToEasingType(overrideParams_.easing));

        // 演出の重みが正の場合だけ演出姿勢を解決し、開始中は開始時の姿勢、終了中は通常姿勢から合成する。
        if (overrideWeight_ > 0.0f) {
            const auto [finalEndEye, finalEndTarget] = resolveOverridePose();

            if (isOverridden_) {
                eye_ = lerpVec3(overrideStartEye_, finalEndEye, overrideWeight_);
                target_ = lerpVec3(overrideStartTarget_, finalEndTarget, overrideWeight_);
            }
            else {
                eye_ = lerpVec3(normalEye, finalEndEye, overrideWeight_);
                target_ = lerpVec3(normalTarget, finalEndTarget, overrideWeight_);
            }

            // 通常領域へ入り切る前なら、その時間補間で残っている差も次の距離帯に引き継ぐ。
            regionFollowLag_.eye = regionFollowLag_.eye + (eye_ - finalEndEye);
            regionFollowLag_.target = regionFollowLag_.target + (target_ - finalEndTarget);
            SyncRotationToCurrentView();
        }
    }
    else {
        if (isOverridden_) {
            const auto [finalEndEye, finalEndTarget] = resolveOverridePose();

            eye_ = finalEndEye;
            target_ = finalEndTarget;
            overrideWeight_ = 1.0f;
            SyncRotationToCurrentView();
        }
        else {
            overrideWeight_ = 0.0f;
        }
    }

    // 範囲カメラでも基準ショットを保持し、手動操作は小さな見回しだけを合成する。
    if (IsGuidedGameplay() && regionProjectionActive_ && overrideWeight_ > 0.0f) {
        const auto offset = eye_ - target_;
        const auto rotate = sMath.MakeRotateXMatrix(guidedLookOffset_.y * overrideWeight_) *
            sMath.MakeRotateYMatrix(guidedLookOffset_.x * overrideWeight_);
        eye_ = target_ + sMath.TransformNormal(offset, rotate);
        SyncRotationToCurrentView();
    }

    // 範囲ショットはOverride合成後も検査する。従来の演出はこの補正の対象にしない。
    if (regionProjectionActive_ && regionSafetySubject_ && overrideWeight_ > 0.0f && !PreservesComposition()) {
        engine::PhysicsQueryFilter filter = MakeCameraObstacleFilter(regionSafetySubject_);
        filter.refineSphereCastHit = true;
        auto safeEnd = [&](const engine::Vector3& start, const engine::Vector3& end) {
            const engine::Vector3 delta = end - start;
            const float distance = sMath.Length(delta);
            // ほぼ同一点なら方向を正規化できないため、掃引せず終点を使う。
            if (distance <= 0.001f) return end;
            const auto direction = delta * (1.0f / distance);
            const auto hit = CameraSphereCast(start, visibilitySettings_.collisionRadius, direction, distance, filter);
            return hit.isHit ? start + direction * (std::max)(0.0f, hit.distance - 0.05f) : end;
        };
        const engine::Aabb bounds = regionSafetySubject_->GetAabb();
        const engine::Vector3 anchor = sMath.Length(bounds.max - bounds.min) > 0.001f
            ? (bounds.min + bounds.max) * 0.5f
            : regionSafetySubject_->GetWorldPosition() + engine::Vector3{0.0f, 0.8f, 0.0f};
        engine::Vector3 safeEye = safeEnd(anchor, eye_);
        // 終点が安全でも、切替の途中で壁を横断しないよう前回視点からも調べる。
        if (hasRegionSafeEye_) safeEye = safeEnd(previousRegionSafeEye_, safeEye);
        eye_ = safeEye;
        previousRegionSafeEye_ = safeEye;
        hasRegionSafeEye_ = true;
        SyncRotationToCurrentView();
    }

    // 位置の確定後に手ブレと画角演出を加算し、最後に描画用行列へ変換する。
    engine::Vector3 mixedShakeOffset = engine::Vector3::kZero;

    for (ShakeLayer& layer : shakeLayers_) {
        const float progress = std::clamp(layer.elapsed / layer.duration, 0.0f, 1.0f);
        const float envelope = (1.0f - progress) * (1.0f - progress);
        // 秒数×毎秒の振動回数で周期数を求め、2π倍して三角関数の位相へ変換します。
        const float phase = layer.elapsed * layer.frequency * 2.0f * std::numbers::pi_v<float>;
        const float amplitude = layer.amplitude * envelope;
        mixedShakeOffset.x += std::sin(phase * 1.13f) * amplitude * layer.axisWeight.x;
        mixedShakeOffset.y += std::cos(phase * 1.37f) * amplitude * layer.axisWeight.y;
        mixedShakeOffset.z += std::sin(phase * 0.79f + 0.7f) * amplitude * layer.axisWeight.z;
        layer.elapsed += frameDelta;
    }

    // 加算した後に終了済みレイヤーを除き、次フレームへの残留を防ぐ。
    shakeLayers_.erase(
        std::remove_if(shakeLayers_.begin(), shakeLayers_.end(), [](const ShakeLayer& layer) {
            return layer.elapsed >= layer.duration;
        }),
        shakeLayers_.end());

    // FOVの開始側と終了側で別の包絡線を使い、複数パルスを合成する。
    float mixedFovOffset = 0.0f;

    for (FovPulseLayer& layer : fovPulseLayers_) {
        const float progress = std::clamp(layer.elapsed / layer.duration, 0.0f, 1.0f);
        float envelope = 0.0f;

        if (progress < layer.attackRatio) {
            const float attack = progress / layer.attackRatio;
            envelope = Easing::SmoothStep(attack);
        } else {
            const float release = (progress - layer.attackRatio) / (1.0f - layer.attackRatio);
            const float inverse = 1.0f - release;
            envelope = inverse * inverse;
        }

        mixedFovOffset += layer.amountRadians * envelope;
        layer.elapsed += frameDelta;
    }

    fovPulseLayers_.erase(
        std::remove_if(fovPulseLayers_.begin(), fovPulseLayers_.end(), [](const FovPulseLayer& layer) {
            return layer.elapsed >= layer.duration;
        }),
        fovPulseLayers_.end());

    engine::Vector3 lens = {fovY_, nearClip_, farClip_};
    // 範囲投影への進入と退出では、異なる開始・終端のレンズから同じ演出の重みを適用する。
    if (regionProjectionActive_) {
        if (isOverridden_) {
            // 距離補間の外端ではその時点の通常レンズへ戻す。時間補間は従来の開始レンズを使う。
            const auto start = UsesRegionDistanceWeight() ? lens : regionProjectionStart_;
            lens = start + (regionProjection_ - start) * overrideWeight_;
        } else {
            const float weight = std::clamp(overrideWeight_ / regionProjectionExitWeight_, 0.0f, 1.0f);
            lens = lens + (regionProjection_ - lens) * weight;
        }
    }

    // 領域の最終構図と基礎レンズで見切れを評価する。手ブレと一時的な画角演出は描画時にだけ加える。
    UpdateGuidedLockOnFraming(lens.x, lens.y, frameDelta);
    UpdateRegionSubjectFraming(lens.x, lens.y, frameDelta);
    const auto viewEye = GetEye() + mixedShakeOffset;
    const auto viewTarget = GetTargetPoint() + mixedShakeOffset * 0.25f;
    engine::Vector3 forward = viewTarget - viewEye;
    engine::Vector3 currentUp = up_;

    // 真上・真下を見るとLookAtの上方向が視線と平行になるため、別の上方向を選ぶ。
    if (std::abs(forward.x) < 0.001f && std::abs(forward.z) < 0.001f) {
        if (forward.y < 0.0f) {
            currentUp = { 0.0f, 0.0f, 1.0f };
        }
        else {
            currentUp = { 0.0f, 0.0f, -1.0f };
        }
    }

    viewMatrix_ = sMath.MakeLookAtMatrix(viewEye, viewTarget, currentUp);
    const float renderFov = std::clamp(lens.x + mixedFovOffset, 5.0f * std::numbers::pi_v<float> / 180.0f, 170.0f * std::numbers::pi_v<float> / 180.0f);
    // 切替に引き継ぐ基礎画角へ演出分を含めると、次フレームで同じPulseが二重に加算される。
    renderedProjection_ = lens;
    projectionMatrix_ = sMath.MakePerspectiveFovMatrix(renderFov, aspectRatio_, lens.y, lens.z);
    RefreshDerivedMatrices();
}

// 設置構図の画面端で自機の判定箱を収める。視点と注視点の差を保つので視線とレンズは変わらない。
void Camera::UpdateRegionSubjectFraming(float fov, float nearClip, float deltaTime) {
    const bool eligible = PreservesComposition() && followObject_ && !isEyeFrozen_ &&
        !bossFramingActive_ && followMode_ != FollowMode::kLockOn &&
        (!isOverridden_ || regionProjectionActive_);
    // 専用演出や自由視点に入った場合は、それまでの領域補正を持ち越さない。
    if (!eligible) {
        regionFramingOffset_ = {};
        hasRegionSubjectFraming_ = false;
        return;
    }
    const bool tracksSubject = keepRegionSubjectInFrame_ && regionSafetySubject_ == followObject_ &&
        overrideWeight_ > 0.0f;
    // 領域外でも残量がある間だけ復帰処理を続ける。
    if (!tracksSubject && !hasRegionSubjectFraming_) return;

    const auto forward = target_ - eye_;
    const auto up = std::abs(forward.x) < 0.001f && std::abs(forward.z) < 0.001f
        ? engine::Vector3{0.0f, 0.0f, forward.y < 0.0f ? 1.0f : -1.0f} : up_;
    // 視線を作れない瞬間は平行移動の軸も決められない。
    if (sMath.Length(forward) <= 0.001f) {
        regionFramingOffset_ = {};
        hasRegionSubjectFraming_ = false;
        return;
    }
    const auto view = sMath.MakeLookAtMatrix(eye_, target_, up);
    engine::Vector2 desired{}, minimum{}, maximum{};
    bool constrainToScreen = false;

    // 全頂点の許容範囲を重ね、判定箱を収められる最小の画面内移動を求める。
    if (tracksSubject) {
        auto bounds = followObject_->GetAabb();
        // 判定箱を持たない対象は、ワールド原点ではなく実際の位置を使う。
        if (sMath.Length(bounds.max - bounds.min) <= 0.001f) {
            bounds.min = bounds.max = followObject_->GetWorldPosition();
        }
        // 自機が視点の背面にある場合は、この平行移動では見える奥行きに戻せない。
        if (sMath.Transform((bounds.min + bounds.max) * 0.5f, view).z > nearClip) {
            const float halfHeight = std::tan(std::clamp(fov, 0.09f, 2.96f) * 0.5f);
            const float halfWidth = halfHeight * aspectRatio_;
            const float infinity = (std::numeric_limits<float>::infinity)();
            engine::Vector2 innerMin{-infinity, -infinity}, innerMax{infinity, infinity};
            minimum = {-infinity, -infinity};
            maximum = {infinity, infinity};
            for (float x : {bounds.min.x, bounds.max.x}) {
                for (float y : {bounds.min.y, bounds.max.y}) {
                    for (float z : {bounds.min.z, bounds.max.z}) {
                        const auto point = sMath.Transform({x, y, z}, view);
                        const float depth = (std::max)(point.z, nearClip);
                        const float width = depth * halfWidth;
                        const float height = depth * halfHeight;
                        innerMin.x = (std::max)(innerMin.x, point.x - width * 0.76f);
                        innerMin.y = (std::max)(innerMin.y, point.y - height * 0.72f);
                        innerMax.x = (std::min)(innerMax.x, point.x + width * 0.76f);
                        innerMax.y = (std::min)(innerMax.y, point.y + height * 0.72f);
                        minimum.x = (std::max)(minimum.x, point.x - width * 0.94f);
                        minimum.y = (std::max)(minimum.y, point.y - height * 0.90f);
                        maximum.x = (std::min)(maximum.x, point.x + width * 0.94f);
                        maximum.y = (std::min)(maximum.y, point.y + height * 0.90f);
                    }
                }
            }
            // 近すぎて箱が画面より大きいときは、収まる区間の代わりに箱の中心を選ぶ。
            const auto nearest = [](float lo, float hi) {
                return lo <= hi ? std::clamp(0.0f, lo, hi) : (lo + hi) * 0.5f;
            };
            desired = {nearest(innerMin.x, innerMax.x), nearest(innerMin.y, innerMax.y)};
            constrainToScreen = true;
        }
    }

    // 内側の余白から補正を始め、中央側へ戻る間は少し遅く元の構図へ戻す。
    const auto smooth = [deltaTime](float current, float goal) {
        const float response = std::abs(goal) > std::abs(current) ? 8.0f : 4.0f;
        return current + (goal - current) * (1.0f - std::exp(-response * deltaTime));
    };
    regionFramingOffset_.x = smooth(regionFramingOffset_.x, desired.x);
    regionFramingOffset_.y = smooth(regionFramingOffset_.y, desired.y);
    // 移動や切り返しが速いときも、平滑化後の位置が外側の余白を越えないよう制限する。
    if (constrainToScreen) {
        if (minimum.x <= maximum.x) {
            regionFramingOffset_.x = std::clamp(regionFramingOffset_.x, minimum.x, maximum.x);
        }
        if (minimum.y <= maximum.y) {
            regionFramingOffset_.y = std::clamp(regionFramingOffset_.y, minimum.y, maximum.y);
        }
    }
    hasRegionSubjectFraming_ = std::hypot(regionFramingOffset_.x, regionFramingOffset_.y) > 0.001f;
    // 残った微小量は次の領域まで持たず、基準位置をそのまま描画する。
    if (!hasRegionSubjectFraming_) {
        regionFramingOffset_ = {};
        return;
    }

    // ビュー行列の右軸と上軸から世界座標の平行移動を作り、表示用の両端へ同じ量を足す。
    const engine::Vector3 right{view.m[0][0], view.m[1][0], view.m[2][0]};
    const engine::Vector3 viewUp{view.m[0][1], view.m[1][1], view.m[2][1]};
    const auto offset = right * regionFramingOffset_.x + viewUp * regionFramingOffset_.y;
    regionFramingEye_ = eye_ + offset;
    regionFramingTarget_ = target_ + offset;
}

// 基準構図の余白に二体を収めるための後退距離を求める。カメラ角とレンズは維持する。
void Camera::UpdateGuidedLockOnFraming(float fov, float nearClip, float deltaTime) {
    // ボス構図・演出・視点固定には専用制御があるため、通常戦闘の引き補助を解除する。
    if (!IsGuidedGameplay() || !followObject_ || bossFramingActive_ || isEyeFrozen_ ||
        (!regionProjectionActive_ && (isOverridden_ || overrideWeight_ > 0.0f))) {
        guidedLockOnPullback_ = 0.0f;
        return;
    }
    const bool hasTarget = followMode_ == FollowMode::kLockOn && targetObject_;
    // 対象も復帰する距離もない間は、投影や地形の探索を行わない。
    if (!hasTarget && guidedLockOnPullback_ <= 0.0f) {
        return;
    }

    const auto direction = target_ - eye_;
    const float viewDistance = sMath.Length(direction);
    // 視線が作れない場合は後退方向も求められないため、基準視点を使う。
    if (viewDistance <= 0.001f) {
        guidedLockOnPullback_ = 0.0f;
        return;
    }
    const auto forward = direction / viewDistance;
    float desired = 0.0f;
    // 解除時は目標を0にし、残っている引き幅から復帰する。
    if (hasTarget) {
        const auto up = std::abs(forward.x) < 0.001f && std::abs(forward.z) < 0.001f
            ? engine::Vector3{0.0f, 0.0f, forward.y < 0.0f ? 1.0f : -1.0f} : up_;
        const auto view = sMath.MakeLookAtMatrix(eye_, target_, up);
        const float halfHeight = std::tan(std::clamp(fov, 0.09f, 2.96f) * 0.5f);
        const float safeX = halfHeight * aspectRatio_ * 0.86f;
        const float safeY = halfHeight * 0.82f;
        const auto requiredFor = [&](const engine::Object3D& subject) {
            auto bounds = subject.GetAabb();
            // 判定箱のない対象は原点ではなくオブジェクトの現在位置で調べる。
            if (sMath.Length(bounds.max - bounds.min) <= 0.001f) {
                bounds.min = bounds.max = subject.GetWorldPosition();
            }
            // 視点の後ろに回った対象は、距離だけで追い続けない。
            if (sMath.Transform((bounds.min + bounds.max) * 0.5f, view).z <= nearClip) {
                return 0.0f;
            }

            // 引くと変わるのは奥行きだけ。箱の各頂点が余白に入るために必要な奥行きを求める。
            float required = 0.0f;
            for (const float x : {bounds.min.x, bounds.max.x}) {
                for (const float y : {bounds.min.y, bounds.max.y}) {
                    for (const float z : {bounds.min.z, bounds.max.z}) {
                        const auto point = sMath.Transform({x, y, z}, view);
                        const float fitDepth = (std::max)({std::abs(point.x) / safeX, std::abs(point.y) / safeY, nearClip});
                        required = (std::max)(required, fitDepth - point.z);
                    }
                }
            }
            return required;
        };
        const float maxPullback = (std::min)(8.0f, viewDistance * 0.35f);
        desired = std::clamp((std::max)(requiredFor(*followObject_), requiredFor(*targetObject_)), 0.0f, maxPullback);
    }

    // 画面端へは早めに反応し、中央へ戻ったらエディターで設定した応答でゆっくり戻す。
    const float response = guidedFramingResponse_ * (desired > guidedLockOnPullback_ ? 3.0f : 1.0f);
    float distance = guidedLockOnPullback_ + (desired - guidedLockOnPullback_) *
        (1.0f - std::exp(-response * deltaTime));
    // 復帰の最後に微小な距離を残さず、基準の視点に戻す。
    if (distance < 0.005f) {
        guidedLockOnPullback_ = 0.0f;
        return;
    }

    // 追加する後退区間だけを球で検査し、壁の手前で止める。
    const auto backward = forward * -1.0f;
    auto filter = MakeCameraObstacleFilter(followObject_);
    filter.refineSphereCastHit = true;
    const auto hit = CameraSphereCast(eye_, visibilitySettings_.collisionRadius, backward, distance, filter);
    // 壁が離れた直後も急に引かないよう、実際に進めた距離を次フレームに引き継ぐ。
    if (hit.isHit) {
        distance = std::clamp(hit.distance - 0.05f, 0.0f, distance);
    }
    guidedLockOnPullback_ = distance;
    guidedLockOnEye_ = eye_ + backward * distance;
}

// 固定追従のオフセットを保存する。
void Camera::ConfigFixed(const engine::Vector3& offset) {
    fixedOffset_ = offset;
}

void Camera::ConfigAimable(float distance, float height, const engine::Vector3& angle) {
    // 設定画面の角度は度単位なので、内部の回転表現へ渡す前にラジアンへ変換する。
    aimDistance_ = distance;
    aimHeight_ = height;
    aimAngle_ = angle;
    float toRad = std::numbers::pi_v<float> / 180.0f;
    rotation_.x = angle.x * toRad;
    rotation_.y = angle.y * toRad;
    rotation_.z = angle.z * toRad;
}

// 一人称視点を追従対象からずらすためのオフセットを保存する。
void Camera::ConfigFirstPerson(const engine::Vector3& eyeOffset) {
    firstPersonOffset_ = eyeOffset;
}

void Camera::SnapToThirdPerson(float distance, float height, float pitch) {
    collisionDistance_ = -1.0f;
    // 追従補間の途中値も更新し、モード切り替え直後のカメラの滑りをなくす。
    // 対象なしでは視点を算出できないため、衝突距離の初期化だけで戻る。
    if (!followObject_)
        return;

    // ワープ・復帰では以前の足場の高さを持ち越さない。
    followHeight_ = followObject_->GetWorldPosition().y;
    hasFollowHeight_ = true;
    followMode_ = FollowMode::kAimable;
    aimDistance_ = distance;
    aimHeight_ = height;
    rotation_.x = pitch;

    engine::Vector3 playerPos = followObject_->GetWorldPosition();
    engine::Vector3 targetPos = playerPos;
    targetPos.y += aimHeight_;

    engine::Matrix4x4 rotateMat = sMath.MakeRotateXMatrix(rotation_.x) * sMath.MakeRotateYMatrix(rotation_.y);
    engine::Vector3 offset = { 0.0f, 0.0f, -aimDistance_ };
    offset = sMath.TransformNormal(offset, rotateMat);

    smoothTarget_ = targetPos;
    smoothEye_ = targetPos + offset;
    target_ = smoothTarget_;
    SetEye(smoothEye_);
    isEyeFrozen_ = false;
}

// 反転などを適用済みの視点入力から、現在のモードに合う角度を更新する。
void Camera::AddRotation(const engine::Vector2& mouseDelta) {
    // ガイド中は入力が有効な場合だけ基準構図への補助角度を加え、自由視点の向きは回さない。
    if (IsGuidedGameplay()) {
        if (!isInputEnabled_) {
            return;
        }

        const float speed = 0.005f * rotationSensitivity_;
        guidedLookOffset_.x = std::clamp(guidedLookOffset_.x + mouseDelta.x * speed, -guidedYawLimit_, guidedYawLimit_);
        guidedLookOffset_.y = std::clamp(guidedLookOffset_.y + mouseDelta.y * speed, -guidedPitchLimit_, guidedPitchLimit_);
        guidedInputThisFrame_ = mouseDelta.x != 0 || mouseDelta.y != 0;
        return;
    }
    manualLookInput_ = manualLookInput_ || mouseDelta.x != 0.0f || mouseDelta.y != 0.0f;
    // Aimable と FirstPerson で共用の回転処理
    const float rotateSpeed = 0.005f * rotationSensitivity_;
    rotation_.x += mouseDelta.y * rotateSpeed;
    rotation_.y += mouseDelta.x * rotateSpeed;

    // X軸の回転（ピッチ）に制限をかける
    const float pitchLimit = std::numbers::pi_v<float> / 2.0f - 0.01f; // 90度手前
    rotation_.x = std::max(-pitchLimit, std::min(pitchLimit, rotation_.x));

    // Y軸の回転（ヨー）は 2PI でラップアラウンド
    if (rotation_.y > std::numbers::pi_v<float>) {
        rotation_.y -= 2.0f * std::numbers::pi_v<float>;
    }
    if (rotation_.y < -std::numbers::pi_v<float>) {
        rotation_.y += 2.0f * std::numbers::pi_v<float>;
    }
}

// カメラ入力の所有者が切り替わるときは、直前の横見回しを破棄する。
void Camera::SetInputEnabled(bool enabled) {
    isInputEnabled_ = enabled;
    // 演出がカメラを引き受けた瞬間に、それまでの見回しを捨てる。
    if (!enabled) ResetGuidedPeek();
}

// 誘導構図の高さと見下ろし角を保ち、入力から求めた横の角度だけを滑らかに重ねる。
void Camera::UpdateGuidedPeek(float mouseDeltaX, float stickX, float deltaTime) {
    // 演出や自由操作に切り替わった後に、前の横見回しを再適用しない。
    if (!IsGuidedGameplay() || !isInputEnabled_) {
        ResetGuidedPeek();
        return;
    }

    UpdateHorizontalPeek(mouseDeltaX, stickX, deltaTime);
}

float Camera::UpdateFixedShotPeek(float mouseDeltaX, float stickX, float deltaTime) {
    // 固定ショットを所有するシーンから操作を許可された間だけ横見回しを計算する。
    if (followMode_ != FollowMode::kFixedPoint || !isInputEnabled_) {
        ResetGuidedPeek();
        return 0.0f;
    }

    UpdateHorizontalPeek(mouseDeltaX, stickX, deltaTime);
    return guidedLookOffset_.x;
}

void Camera::UpdateHorizontalPeek(float mouseDeltaX, float stickX, float deltaTime) {
    constexpr float kMouseHoldSeconds = 0.4f;
    constexpr float kMouseRadiansPerUnit = 0.005f;
    constexpr float kPeekResponse = 16.0f;
    const float step = std::clamp(deltaTime, 0.0f, 0.1f);
    guidedPeekActive_ = true;

    // スティックは倒した量を目標角度にする。機器を切り替えたらマウスの保持を終える。
    float targetYaw = 0.0f;
    bool hasTarget = false;
    if (stickX != 0.0f) {
        guidedPeekMouseHold_ = 0.0f;
        targetYaw = std::clamp(stickX, -1.0f, 1.0f) * guidedYawLimit_;
        hasTarget = true;
    } else {
        // マウスを止めても、対象を確かめられる時間だけ角度を残す。
        if (mouseDeltaX != 0.0f) {
            const float baseYaw = guidedPeekMouseHold_ > 0.0f ? guidedPeekMouseYaw_ : guidedLookOffset_.x;
            guidedPeekMouseYaw_ = std::clamp(baseYaw + mouseDeltaX * kMouseRadiansPerUnit * rotationSensitivity_,
                -guidedYawLimit_, guidedYawLimit_);
            guidedPeekMouseHold_ = kMouseHoldSeconds;
        } else {
            // 最後の入力から保持時間が過ぎたフレームで中央へ戻し始める。
            guidedPeekMouseHold_ = (std::max)(0.0f, guidedPeekMouseHold_ - step);
        }
        hasTarget = guidedPeekMouseHold_ > 0.0f;
        targetYaw = hasTarget ? guidedPeekMouseYaw_ : 0.0f;
    }

    // 見回しは素早く追従し、中央へ戻る速さはエディターの既存設定に従う。
    const float response = hasTarget ? kPeekResponse : guidedReturnResponse_;
    const float blend = 1.0f - std::exp(-response * step);
    const float yaw = std::lerp(guidedLookOffset_.x, targetYaw, blend);
    guidedLookOffset_ = {std::clamp(yaw, -guidedYawLimit_, guidedYawLimit_), 0.0f};

    // このフレームの角度が確定したため、Updateの従来の減衰は重ねない。
    guidedInputThisFrame_ = true;
}

void Camera::ResetGuidedPeek() {
    // この操作を使っていないカメラの補助角度には触れない。
    if (!guidedPeekActive_) return;

    guidedPeekActive_ = false;
    guidedPeekMouseYaw_ = 0.0f;
    guidedPeekMouseHold_ = 0.0f;
    guidedLookOffset_ = {};
    guidedInputThisFrame_ = false;
}

// マウス移動から角度への倍率を設定し、極端に低い・高い感度を制限する。
void Camera::SetRotationSensitivity(float sensitivity) {
    rotationSensitivity_ = std::clamp(sensitivity, 0.2f, 2.0f);
}

void Camera::SyncRotationToCurrentView() {
    static engine::Math sMath;

    engine::Vector3 currentTarget = target_;

    // 現在のカメラ位置(eye_)から、注視点(currentTarget)への方向ベクトル
    engine::Vector3 forward = currentTarget - eye_;
    float distanceValue = sMath.Length(forward);

    // 視点と注視点がほぼ同じなら、方向を正規化せず +Z を仮の方向にする。
    if (distanceValue < 0.001f) {
        forward = { 0.0f, 0.0f, 1.0f };
    }
    else {
        forward = sMath.Normalize(forward);
    }

    // 方向ベクトルから、ヨー(Y軸)とピッチ(X軸)の角度を逆算
    rotation_.y = std::atan2(forward.x, forward.z);
    rotation_.x = std::asin(-forward.y);

    // 真上・真下を向きすぎないように制限
    const float pitchLimit = std::numbers::pi_v<float> / 2.0f - 0.01f;
    rotation_.x = std::max(-pitchLimit, std::min(pitchLimit, rotation_.x));

    // カメラの距離も現在の距離に同期する（一瞬で近づくのを防ぐ）
    aimDistance_ = distanceValue;
}

// 描画上の揺れを秒数・振幅・毎秒の振動数と軸重みで一層登録する。
void Camera::StartShake(float duration, float amplitude, float frequency, const engine::Vector3& axisWeight) {
    ShakeLayer layer;
    layer.duration = std::max(duration, 0.01f);
    layer.amplitude = std::max(amplitude, 0.0f);
    layer.frequency = std::max(frequency, 1.0f);
    layer.axisWeight = axisWeight;
    shakeLayers_.push_back(layer);
}

// 角度の増減をラジアンで受け取り、全期間のうち指定割合を立ち上がりに使う。
void Camera::StartFovPulse(float duration, float amountRadians, float attackRatio) {
    FovPulseLayer layer;
    layer.duration = std::max(duration, 0.01f);
    layer.amountRadians = amountRadians;
    layer.attackRatio = std::clamp(attackRatio, 0.01f, 0.95f);
    fovPulseLayers_.push_back(layer);
}

// シーンや演出を切り替えるとき、残っている揺れと画角パルスを破棄する。
void Camera::ClearPresentationLayers() {
    shakeLayers_.clear();
    fovPulseLayers_.clear();
}

void Camera::StartOverride(const CameraOverrideParams& params) {
    // 別のショットへ切り替える時も、現在の視点を始点にして新しい補間を先頭から始める。
    ++overrideRevision_;
    ClearRegionProjection();
    isOverridden_ = true;
    overrideParams_ = params;
    overrideDuration_ = (std::max)(params.duration, 0.0f);
    overrideStartEye_ = GetEye();
    overrideStartTarget_ = GetTargetPoint();
    overrideFollowInitialized_ = false;

    overrideTimer_ = 0.0f;
    overrideWeight_ = 0.0f;
}

Camera::RegionPoseOffset Camera::StartRegionOverride(const CameraOverrideParams& params) {
    // 前フレームに設定された領域姿勢との差を取る。今回の移動量やワープ距離を遅れに含めない。
    const RegionPoseOffset offset{regionFollowLag_.eye, regionFollowLag_.target, renderedProjection_ - regionProjection_};
    const bool resumeFollow = UsesRegionDistanceWeight();
    StartOverride(params);
    // 領域切替は基準視点から補間し、前の引き補助を重ねて適用しない。
    overrideStartEye_ = eye_;
    overrideStartTarget_ = target_;
    // StartOverride は初期化フラグだけを落とす。距離帯で記録した補正前の姿勢から追従を再開する。
    if (resumeFollow) overrideFollowInitialized_ = true;
    regionFollowLag_ = {};
    return offset;
}

void Camera::EndOverride(float duration) {
    // 範囲投影から戻るときは、現在のレンズと演出の重みを退出側の基準にする。
    if (regionProjectionActive_) {
        regionProjection_ = renderedProjection_;
        regionProjectionExitWeight_ = (std::max)(0.0001f, overrideWeight_);
    }
    regionDistanceWeight_ = -1.0f;
    isOverridden_ = false;
    overrideDuration_ = (std::max)(duration, 0.0f);
    overrideStartEye_ = eye_;
    overrideStartTarget_ = target_;

    // 終了中に追従Objectが元の場所へ戻っても画面が引っ張られないよう、最後の構図を固定します。
    overrideParams_.eyeSource = OverrideEyeSource::kFixed;
    overrideParams_.targetSource = OverrideTargetSource::kFixed;
    overrideParams_.eyeObject = nullptr;
    overrideParams_.eyeReferenceObject = nullptr;
    overrideParams_.targetFollowObject = nullptr;
    overrideParams_.fixedEyePos = eye_;
    overrideParams_.fixedTargetPos = target_;
    overrideParams_.trackEyeX = false;
    overrideParams_.trackEyeY = false;
    overrideParams_.trackEyeZ = false;
    overrideParams_.trackTargetX = false;
    overrideParams_.trackTargetY = false;
    overrideParams_.trackTargetZ = false;
    overrideFollowInitialized_ = false;

    // 現在の切替量を新しい退場時間の時計へ換算し、終了処理で減少させる初期値にします。
    overrideTimer_ = overrideWeight_ * overrideDuration_;
}

} // namespace engine
