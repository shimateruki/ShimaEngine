#pragma once

#include "engine/utility/math/Math.h"
#include "engine/animation/AnimatorController.h"
#include "engine/animation/BodyAnimationClip.h"

#include <string>
#include <unordered_map>

class Player;

// 通常移動とコピー能力の姿勢を合成し、Player のスライムモデルへ適用します。
// 関連：Playerの状態から見た目の伸縮と能力姿勢を求め、移動・命中判定は変更しない。
// 主な入口：Reset / Update
class PlayerSlimeAnimator {
  public:
    // 基本姿勢。コピー技の一時姿勢は AbilityPose で重ねます。
    enum class Mode { kIdle, kRun, kJump, kDash, kAimHook, kShootHook, kPullEnemy, kCarry, kGateReturn, kDisabled };

    enum class AbilityPose {
        kNone,
        kGuard,
        kBlazeDash,
        kSlowFall,
    };

    /// <summary>基準スケールと前フレームの姿勢を初期化します。</summary>
    /// <param name="player">設定時に現在姿勢を同期する対象。省略できます。</param>
    void Reset(const engine::Vector3& baseScale, Player* player = nullptr);

    void SetMode(Mode mode);
    void SetWhipPose(const engine::Vector3& scale, const engine::Vector3& rotation, const engine::Vector3& shear = {}) {
        // 溜めや振り抜きの途中は通常の鞭姿勢を優先し、戻り演出のフラグを外します。
        whipReturnPoseActive_ = false; whipPoseActive_ = true; whipPose_.scale = scale; whipPose_.rotate = rotation; whipPose_.shear = shear;
    }
    const engine::BodyAnimationClip::Sample& GetWhipPose() const { return whipPose_; }
    float GetPullProgress() const { return pullProgress_; }
    void SetWhipReturnPose(const engine::BodyAnimationClip::Sample& pose) {
        // 振り抜き後は鞭の状態を抜けても、終了の合図までは描画姿勢の復帰を続けます。
        whipReturnPoseActive_ = true; whipPoseActive_ = true; whipPose_ = pose;
    }
    void ClearWhipPose() { whipReturnPoseActive_ = false; whipPoseActive_ = false; whipPose_ = {}; }

    Mode GetMode() const { return mode_; }

    // ワールド座標の進行方向。ゼロ長の場合は前方向を使う。
    void SetMotionDirection(const engine::Vector3& direction);

    // 引き寄せ演出に使う水平の向きを設定する。
    void SetPullDirection(const engine::Vector3& direction);

    // 引き寄せの進行率を0〜1に収め、描画姿勢の更新に使う。
    void SetPullProgress(float progress);

    // 溜め率と姿勢の強さは 0～1 に丸める。
    void SetJumpCharge(float chargeRate);

    // 物理ジャンプが実行された時だけ踏み切りの伸びを開始します。
    void TriggerJumpTakeoff();

    // 接地判定側で確定した衝撃の強さを、身体の着地反動へ渡します。
    void TriggerLanding(float impactRate);

    void SetAbilityPose(AbilityPose pose, float strength = 1.0f);

    // 指定スケールへの短い反動を重ねる。duration の単位は秒。
    void TriggerImpulse(const engine::Vector3& scale, float duration);

    /// <summary>通常移動と別レイヤーで能力モーションを再生します。</summary>
    /// <param name="clipName">Animation Workbench で編集したクリップ名</param>
    /// <returns>クリップが見つかり、再生を開始できたか</returns>
    bool PlayAbilityMotion(const std::string& clipName, bool loop = false, float playbackSpeed = 1.0f,
                           float blendInDuration = 0.06f, float blendOutDuration = 0.10f);

    // 指定秒数で能力モーションをフェードアウトする。即時解除は ClearAbilityMotion を使う。
    void StopAbilityMotion(float blendOutDuration = 0.08f);

    // 再生状態を即時破棄する。player を渡した場合は描画用の変形も戻す。
    void ClearAbilityMotion(Player* player = nullptr);

    void Update(Player* player, float deltaTime);

    // 編集済み Controller と BodyClip を再読込する。失敗時は旧データを保持せず未読込状態にする。
    bool ReloadController();

    const engine::AnimatorControllerAsset* GetControllerAsset() const {
        return controllerLoaded_ ? &controllerAsset_ : nullptr;
    }

    // エディターがゲーム本編の現在StateとParameterを確認するための参照です。
    engine::AnimatorControllerRuntime* GetControllerRuntime() { return controllerLoaded_ ? &controllerRuntime_ : nullptr; }

  private:
    // XZ平面の単位方向を返し、ほぼゼロの場合は+Zへ置き換えます。
    engine::Vector3 NormalizeOrForward(const engine::Vector3& direction) const;

    // 速度とモード時計から伸縮を作り、Idle・Run・Jumpなどの質感を分ける。
    engine::Vector3 BuildModeScale(Player* player, float deltaTime) const;

    // 移動中は進行方向へ傾け、停止中は小さな揺れだけを残す。
    engine::Vector3 BuildModeRotation(Player* player) const;

    bool TryBuildAuthoredBodyPose(Player* player, engine::Vector3& scaleOut, engine::Vector3& rotationOut,
                                  engine::Vector3& visualOffsetOut) const;

    // Clipを評価した後に開始・終了時の重みを掛け、基本姿勢へ滑らかに戻す。
    void UpdateAbilityMotion(float deltaTime, engine::Vector3& visualScale, engine::Vector3& visualRotation, engine::Vector3& visualOffset,
                             engine::Vector3& visualShear, float& shearPivotY);

    // ガードなどの一時姿勢を基本モードの姿勢へ強度付きで重ねる。
    void ApplyAbilityPose(engine::Vector3& scale, engine::Vector3& rotation) const;

    // Stateが参照するBody Clipだけを一度ずつ読み込み、重複Assetを共有する。
    void ReloadBodyClips();

    static const char* GetStateName(Mode mode);

    // 通常移動、着地反動、能力モーションの時間は独立して進めます。
    bool whipReturnPoseActive_ = false;
    bool whipPoseActive_ = false;
    engine::BodyAnimationClip::Sample whipPose_;
    Mode mode_ = Mode::kIdle;
    float modeTimer_ = 0.0f; // アニメーションモードに使う経過秒数。
    float runMotionTime_ = 0.0f;
    float runSpeedRate_ = 0.0f;
    engine::Vector3 previousPosition_{}; // 移動量から向き・速度を求めるための前回位置。
    bool hasPositionHistory_ = false; // 前回位置が有効か。リセット直後の見かけの大移動を除外する。

    float jumpChargeRate_ = 0.0f;
    float pullProgress_ = 0.0f;

    AbilityPose abilityPose_ = AbilityPose::kNone;
    float abilityPoseStrength_ = 0.0f;

    float impulseTimer_ = 0.0f; // 一時的な伸縮までの残り秒数。
    float impulseDuration_ = 0.0f;

    float modeTransitionTimer_ = 0.0f; // 表示姿勢の切替までの残り秒数。
    bool modeTransitionCapturePending_ = false;
    engine::Vector3 modeTransitionStartScale_ = {2.0f, 2.0f, 2.0f};
    engine::Vector3 modeTransitionStartRotation_ = engine::Vector3::kZero;

    float jumpTakeoffStretchTimer_ = 0.0f; // 離陸時の伸びまでの残り秒数。
    float landingHoldTimer_ = 0.0f; // 着地の溜めまでの残り秒数。
    float landingSquashTimer_ = 0.0f; // 着地時の潰れまでの残り秒数。
    float landingReboundTimer_ = 0.0f; // 着地後の反動までの残り秒数。
    float landingImpactRate_ = 1.0f;

    engine::Vector3 baseScale_ = {2.0f, 2.0f, 2.0f};
    engine::Vector3 motionDirection_ = {0.0f, 0.0f, 1.0f};
    engine::Vector3 pullDirection_ = {0.0f, 0.0f, 1.0f};

    engine::Vector3 impulseScale_ = {2.0f, 2.0f, 2.0f};

    // 読み込んだ Controller と BodyClip。ファイル再読み込み時に差し替えます。
    engine::AnimatorControllerAsset controllerAsset_;
    engine::AnimatorControllerRuntime controllerRuntime_;
    std::unordered_map<std::string, engine::BodyAnimationClip> bodyClips_;

    engine::BodyAnimationClip abilityMotionClip_;
    std::string abilityMotionName_;
    std::string abilityMotionClipAssetName_; // Stateの参照先変更後に同名攻撃を再読込するための実ファイル名。

    float abilityMotionTimer_ = 0.0f; // 能力クリップの再生に使う経過秒数。
    float abilityMotionPlaybackSpeed_ = 1.0f; // 能力クリップの再生倍率。1が等速。

    float abilityMotionBlendInDuration_ = 0.06f;
    float abilityMotionBlendOutDuration_ = 0.10f;

    float abilityMotionStopTimer_ = 0.0f; // 能力クリップの停止ブレンドまでの残り秒数。
    float abilityMotionStopDuration_ = 0.0f;

    bool abilityMotionActive_ = false;
    bool abilityMotionLoop_ = false; // クリップ終端で先頭へ戻すか。
    bool abilityMotionStopping_ = false;

    bool controllerLoaded_ = false; // AnimatorControllerの読込が成功しているか。

    // LocomotionMode(Int) が定義されたAssetでは遷移条件をJSON側で評価します。
    bool useModeTransitions_ = false;
};
