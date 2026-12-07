#pragma once

// GameSelectSceneの解錠・ゲート演出で共有する時刻と計算。シーン個体の演出状態は保持しない。
#include "engine/utility/math/Math.h"
#include <cstdint>
#include <string>
namespace engine { class Object3D; }

// ステージセレクト内部の共通計算。状態やObjectの所有権は保持しない。
// 演出時刻はシナリオ JSON に置き、ここには共通の計算と固定設定だけを持つ。
namespace stageSelectDetail {
constexpr uint32_t kStageSelectSolidMask = 0xFFFFFFFFu;
constexpr std::int32_t kStageIslandCollisionStripCount = 15;

constexpr const char* kStageClearCrownPrefix = "__Editor_StageClearCrown_";
constexpr const char* kStageClearCrownModel = "Stages/crown";
constexpr float kStageClearCrownBaseScale = 0.42f;
constexpr float kStageClearCrownHeightOffset = 0.85f;

constexpr const char* kCrownIdleParticlePreset = "shared/crown_idle_sparkle";
constexpr const char* kCrownUnlockParticlePreset = "shared/crown_get_burst";
constexpr const char* kCrownUnlockRayParticlePreset = "shared/crown_get_rays";
constexpr const char* kCrownUnlockFountainParticlePreset = "shared/crown_get_twinkle_fountain";
constexpr const char* kCrownUnlockAfterglowParticlePreset = "shared/crown_get_afterglow";

constexpr const char* kGateUnlockCoreParticlePreset = "shared/gate_entry_core_mist";
constexpr const char* kGateUnlockSparkParticlePreset = "shared/gate_entry_pull_sparks";

constexpr const char* kStageGateLockPrefix = "StageSelect_LockSeal_";
constexpr const char* kStageGateCrownKeyPrefix = "StageSelect_CrownKey_";

constexpr const char* kCrownUnlockFlashRingEffectPath = "Resources/json/effect/shared/effect_crown_get_flash_ring.json";
constexpr const char* kCrownUnlockRayFlashEffectPath = "Resources/json/effect/shared/effect_crown_get_ray_flash.json";

constexpr float kCrownCountPresentationDuration = 2.65f;
constexpr float kCrownCountImpactTime = 1.05f;
constexpr float kCrownCountParticleInterval = 0.08f;

// ゲート突入の判定・移動経路を配置のTransformから作るための範囲（ワールド単位）。
// 突入時のカメラと演出秒数はGateEntryPresentationが管理する。

constexpr float kGateEntryMinPlaneThickness = 0.16f;
constexpr float kGateEntryMaxPlaneThickness = 0.42f;

constexpr float kGateEntryMinHalfWidth = 0.85f;
constexpr float kGateEntryMaxHalfWidth = 2.45f;

constexpr float kGateEntryPlayerTouchRadius = 0.24f;
constexpr float kGateEntrySurfaceOffset = 1.18f;
constexpr float kGateEntryInsideDepth = 1.38f;

// 帰還時はゲートから出る構図から、通常追従に戻すまでの経過秒を基準にする。
constexpr float kGateReturnCameraIntroDuration = 0.24f;
constexpr float kGateReturnCameraRestoreStartTime = 1.62f;
constexpr float kGateReturnCameraRestoreDuration = 1.05f;
constexpr float kGateReturnTotalDuration = kGateReturnCameraRestoreStartTime + kGateReturnCameraRestoreDuration;

constexpr float kGateReturnExitForwardOffset = 5.60f;
constexpr float kGateReturnGroundOffsetFromGateOrigin = 1.50f;

constexpr float kGateReturnGroundProbeHeight = 24.0f;
constexpr float kGateReturnGroundProbeDistance = 80.0f;

constexpr float kGateReturnCameraBackDistance = 20.0f;
constexpr float kGateReturnCameraSideOffset = 4.20f;
constexpr float kGateReturnCameraHeight = 3.00f;
constexpr float kGateReturnCameraFocusHeight = 1.15f;
constexpr float kGateReturnCameraLandingFocusRate = 0.72f;

constexpr float kGateReturnThirdPersonDistance = 16.0f;
constexpr float kGateReturnThirdPersonHeight = 3.20f;
constexpr float kGateReturnThirdPersonTargetHeight = 1.45f;
constexpr float kGateReturnThirdPersonPitch = 0.32f;

constexpr float kGateCinematicBarHeight = 0.105f;
constexpr float kGateCinematicBarOpenSpeed = 5.8f;
constexpr float kGateCinematicBarCloseSpeed = 4.2f;

// ゲート面から中心を経て奥へ抜ける三点。すべてワールド座標です。
struct SelectGateEntryRoute {
    engine::Vector3 surface;
    engine::Vector3 center;
    engine::Vector3 inside;
};

// 演出補間用の 0～1 制限とイージング関数。
float SelectClamp01(float value);
// ゲートへの接近を終点付近で減速させる。
float SelectEaseOutCubic(float value);

// 視点から対象を向くカメラ回転と、水平ゲート方向の正規化を求める。
engine::Vector3 SelectLookAtRotation(const engine::Vector3& eye, const engine::Vector3& target);
// ゲートの向きは水平面へ投影し、無効なら代替方向を使う。
engine::Vector3 SelectNormalizeGateDirectionXZ(const engine::Vector3& value, const engine::Vector3& fallback);

// 帰還地点の地面を調べ、安全に配置できる高さを返す。
float SelectResolveGateReturnGroundY(const engine::Vector3& probePosition, const engine::Vector3& gatePos,
                                     const engine::Vector3& stageNodePosition, const engine::Vector3& playerPosition,
                                     const engine::Object3D* ignoredObject);

// ゲートの向きから突入方向と通過用の三点経路を組み立てる。
engine::Vector3 SelectGateEntryDirection(engine::Object3D* gateObject, const engine::Vector3& fallbackDirection);
// ゲート面を基準に前後の通過点を作り、入場経路を配置向きへ合わせる。
SelectGateEntryRoute SelectBuildGateEntryRoute(const engine::Vector3& gatePos, const engine::Vector3& direction, float entryY);

// ゲートと帰還演出の補間に使うイージング、線形補間、ベジェ補間。
float SelectEaseInOutCubic(float value);
// 経路の端を越えないよう補間率を制限する。
engine::Vector3 SelectLerpVector3(const engine::Vector3& a, const engine::Vector3& b, float t);
// 四点の三次Bezierでゲートへ吸い込まれる曲線を作る。
engine::Vector3 SelectBezierVector3(const engine::Vector3& p0, const engine::Vector3& p1, const engine::Vector3& p2, const engine::Vector3& p3, float t);
// 高さを除いた方向がほぼゼロなら、呼び出し側の代替方向を保つ。
engine::Vector3 SelectNormalizeXZ(const engine::Vector3& value, const engine::Vector3& fallback);
// 解放表示の登場時だけ少し行き過ぎて戻る曲線を作る。
float SelectEaseOutBack(float value);
// 入場経路の区間外を参照しないよう補間率を制限する。
engine::Vector3 SelectLerp(const engine::Vector3& a, const engine::Vector3& b, float t);

// 開放・選択・解放演出の状態から島とゲートの表示色・発光量を算出する。
engine::Vector4 GetStageIslandColor(std::int32_t stageIndex, bool unlocked, bool selected, bool unlocking, float pulse);
float GetStageIslandEmissive(bool unlocked, bool selected, bool unlocking, float pulse);
engine::Vector4 GetStageGateModelColor(bool unlocked, bool selected, bool cleared, bool unlocking, float pulse);
float GetStageGateModelEmissive(bool unlocked, bool selected, bool cleared, bool unlocking, float pulse);

// ステージ番号に対応する王冠Object名を生成する。
std::string MakeStageClearCrownName(std::int32_t stageIndex);
} // namespace stageSelectDetail
