#pragma once
#include "engine/graphics/3d/material/MaterialType.h"
#include <cstdint>
#include "Character.h"
#include "game/actor/player/PlayerDefaults.h"
#include "game/actor/player/combat/PlayerAttackInputBuffer.h"
#include "EffectObject3D.h"
#include "IAnimationState.h"
#include "game/actor/player/state/PlayerState.Whip.h"
#include "InputManager.h"
#include "ParticleSystem.h"
#include "game/actor/player/animation/PlayerGateReturnAnimation.h"
#include "game/actor/player/movement/PlayerMover.h"
#include "game/actor/player/combat/PlayerBaseCombatController.h"
#include "game/actor/player/copy/PlayerCopyAbilityController.h"
#include "game/actor/player/animation/PlayerSlimeAnimator.h"
#include "engine/utility/math/Math.h"
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class IMoveStrategy;
namespace engine { class SpriteCommon; }
class BaseEnemy;

/// <summary>プレイヤーの入力、移動、戦闘状態、コピー能力を統合します。</summary>
// 関連：移動はPlayerMover、基本戦闘はPlayerBaseCombatController、コピー能力はPlayerCopyAbilityControllerへ委譲する。
// 主な入口：Initialize / Update / Draw
class Player : public Character {
  public:
    enum class EnemyMorphType {
        kNone = 0,
        kSlime = 1,
        kBomber = 2,
        // 値3～6は廃止したコピー能力とのリプレイ互換用に予約します。
        kFireSlime = 7,
        kThunderSlime = 8,
        kWindSlime = 9,
        kCrown = 10
    };

    // 基本サイクル
    /// <summary>プレイヤーが保持する状態、演出、補助オブジェクトを破棄します。</summary>
    ~Player() override;

    /// <summary>モデルと入力・粒子への参照を設定してプレイヤーを初期化します。</summary>
    /// <param name="common">3D描画の共通基盤。</param>
    /// <param name="inputManager">操作入力の参照元。</param>
    /// <param name="particleSystem">プレイヤー演出に使う粒子システム。</param>
    /// <param name="spriteCommon">既存呼び出しとの互換用。現在の初期化では参照しません。</param>
    void Initialize(engine::Object3DCommon* common, engine::InputManager* inputManager, engine::ParticleSystem* particleSystem,
                    engine::SpriteCommon* spriteCommon = nullptr);

    /// <summary>入力、移動、戦闘状態、コピー能力と演出を一フレーム進めます。</summary>
    /// <param name="deltaTime">前フレームからの経過秒数。</param>
    void Update(float deltaTime) override;

    /// <summary>メインカメラ向けに本体と所有する表示物を描画します。</summary>
    void Draw(ID3D12Resource* pointLightResource, ID3D12Resource* spotLightResource) override;

    /// <summary>指定カメラ向けにプレイヤーの表示物を描画します。</summary>
    /// <param name="previewBufferIndex">プレビュー用の描画バッファ番号。</param>
    void DrawForCamera(engine::Camera* camera, ID3D12Resource* pointLightResource, ID3D12Resource* spotLightResource,
                       std::int32_t previewBufferIndex = 0) override;

    /// <summary>指定カメラ向けに特殊マテリアルの描画パスを実行します。</summary>
    void DrawSpecialMaterialForCamera(engine::Camera* camera, uint32_t depthSrvHandle, uint32_t grabSrvHandle,
                                      std::int32_t previewBufferIndex = 0) override;

    /// <summary>プレイヤーが追加の特殊マテリアル表示物を所有するか返します。</summary>
    bool HasOwnedSpecialMaterialVisuals() const override;

    /// <summary>メインカメラ向けに所有する特殊マテリアル表示物を描画します。</summary>
    void DrawOwnedSpecialMaterialVisuals(uint32_t depthSrvHandle, uint32_t grabSrvHandle) override;

    /// <summary>指定カメラ向けに所有する特殊マテリアル表示物を描画します。</summary>
    void DrawOwnedSpecialMaterialVisualsForCamera(engine::Camera* camera, uint32_t depthSrvHandle, uint32_t grabSrvHandle,
                                                  std::int32_t previewBufferIndex = 0) override;

    /// <summary>HUD はシーン側が描くため、現在この入口では描画を行いません。</summary>
    void DrawUi();

    /// <summary>管理対象の本体スケールを変更し、現在の姿に反映します。</summary>
    void ApplyManagedScale(const engine::Vector3& scale) override;

    // 衝突判定
    /// <summary>他のオブジェクトとの接触を処理します。</summary>
    /// <returns>この接触を処理した場合は true。</returns>
    bool OnCollision(engine::Object3D* other) override;

    // アニメーション・状態管理 (State Pattern)
    /// <summary>現在の状態を終了し、新しいアニメーション状態へ移ります。</summary>
    /// <param name="newState">所有権を受け取る次の状態。</param>
    void ChangeState(std::unique_ptr<engine::IAnimationState> newState);

    /// <summary>指定名の本体アニメーションを再生します。</summary>
    /// <param name="loop">末尾から繰り返す場合は true。</param>
    void PlayAnimation(const std::string& animName, bool loop = true);

    /// <summary>スライム用Animator Controllerを再読み込みします。</summary>
    /// <returns>再読み込みに成功した場合は true。</returns>
    bool ReloadSlimeAnimatorController() { return slimeAnimator_.ReloadController(); }

    /// <summary>現在読み込まれているスライム用Controllerアセットを返します。</summary>
    const engine::AnimatorControllerAsset* GetSlimeAnimatorControllerAsset() const {
        return slimeAnimator_.GetControllerAsset();
    }

    /// <summary>再生状態を変更するスライム用Controllerランタイムを返します。</summary>
    engine::AnimatorControllerRuntime* GetSlimeAnimatorControllerRuntime() {
        return slimeAnimator_.GetControllerRuntime();
    }

    /// <summary>移動や待機など、スライムの基本姿勢モードを設定します。</summary>
    void SetSlimeAnimationMode(PlayerSlimeAnimator::Mode mode);

    /// <summary>スライム姿勢の向きを設定します。</summary>
    void SetSlimeAnimationDirection(const engine::Vector3& direction);

    /// <summary>吸い込み姿勢が向く方向を設定します。</summary>
    void SetSlimePullDirection(const engine::Vector3& direction);

    /// <summary>吸い込み姿勢の進行率を設定します。</summary>
    void SetSlimePullProgress(float progress);

    /// <summary>ジャンプの溜め姿勢を設定します。</summary>
    void SetSlimeJumpCharge(float chargeRate);

    /// <summary>実際にジャンプした時だけ踏み切りの姿勢を開始します。</summary>
    void TriggerSlimeJumpTakeoff();

    /// <summary>コピー能力の姿勢と強さを設定します。</summary>
    void SetSlimeAbilityPose(PlayerSlimeAnimator::AbilityPose pose, float strength = 1.0f);

    /// <summary>指定時間だけスライム本体にスケールの反動を加えます。</summary>
    void TriggerSlimeImpulse(const engine::Vector3& scale, float duration);

    /// <summary>スライム本体に能力モーションを再生します。</summary>
    /// <param name="clipName">AnimatorのState ID。状態が無い場合は本体クリップの名前として使います。</param>
    /// <param name="loop">末尾で繰り返す場合は true。</param>
    /// <param name="playbackSpeed">再生速度の倍率。</param>
    /// <param name="blendInDuration">開始時のブレンド秒数。</param>
    /// <param name="blendOutDuration">終了時のブレンド秒数。</param>
    bool PlaySlimeAbilityMotion(const std::string& clipName, bool loop = false, float playbackSpeed = 1.0f,
                                float blendInDuration = 0.06f, float blendOutDuration = 0.10f);

    /// <summary>能力モーションを指定時間で通常姿勢へ戻します。</summary>
    void StopSlimeAbilityMotion(float blendOutDuration = 0.08f);

    /// <summary>能力モーションの再生状態を即座に消去します。</summary>
    void ClearSlimeAbilityMotion();

    /// <summary>次回の更新に限ってスライム姿勢のモードと向きを上書きします。</summary>
    void ForceSlimeAnimationModeForNextUpdate(PlayerSlimeAnimator::Mode mode, const engine::Vector3& direction);

    /// <summary>指定経路に沿うゲート帰還演出を開始します。</summary>
    void StartGateReturnAnimation(const PlayerGateReturnAnimation::Route& route);

    /// <summary>ゲート帰還演出が進行中か返します。</summary>
    bool IsGateReturnAnimationActive() const;

    /// <summary>ゲート帰還演出が終点に達したか返します。</summary>
    bool IsGateReturnAnimationFinished() const;

    /// <summary>ゲート帰還演出を止めます。</summary>
    /// <param name="restoreControl">元の操作状態を復元する場合は true。</param>
    void StopGateReturnAnimation(bool restoreControl);

    /// <summary>ムービー中の操作をロックし、必要ならコピー能力を保持します。</summary>
    /// <param name="preserveCopyAbility">true のとき、ムービー開始時にコピー能力を解除しません。</param>
    void BeginCinematicLock(bool preserveCopyAbility = false);

    /// <summary>入力・衝突を止めた演出中に、通常の吸い込み姿勢だけを評価します。</summary>
    void StepCinematicPullVisual(float deltaTime, const engine::Vector3& direction, float progress);

    /// <summary>演出中の吸い込み姿勢の一時指定を解除します。</summary>
    void EndCinematicPullVisual();

    /// <summary>演出用ロックを解除し、必要なら操作状態を復元します。</summary>
    void EndCinematicLock(bool restoreControl);

    /// <summary>ムービーなどによりプレイヤー操作がロックされているか返します。</summary>
    bool IsCinematicLocked() const { return isCinematicLocked_; }

    // 通常の地上操作中かを調べる。砲口との距離・向きは呼び出し側が判定する。
    bool CanBeginCannonRide() const;
    // 乗り込み前の位置・衝突設定を控え、座標制御を砲台へ渡す。受付時だけtrue。
    bool BeginCannonRide();
    // 呼び出し側が着地点を確定した後、座標制御と衝突を通常操作へ戻す。
    void EndCannonRide();
    // 砲台の削除や別の演出による中断時は、乗り込み開始位置に戻して制御を解除する。
    void CancelCannonRide();
    bool IsCannonRiding() const { return cannonRide_.active; }
    // 乗り降りに使った押下を、次の有効な通常入力の処理でジャンプに使わない。
    void SuppressCannonJumpThisFrame();

    // 移動制御 (Strategy Pattern)
    /// <summary>移動戦略の所有権を受け取り、以後の移動計算に使用します。</summary>
    void SetMoveStrategy(std::unique_ptr<IMoveStrategy> strategy);

    /// <summary>ダッシュパネルの速度・旋回補正を、解除されるまで適用します。</summary>
    /// <param name="speedMultiplier">移動速度の倍率。</param>
    /// <param name="turnMultiplier">旋回速度の倍率。</param>
    void ApplyDashPanelBoost(float speedMultiplier, float turnMultiplier);

    // UI がパネルの加速状態を読む入口。通常ダッシュやコピー技の状態は含まない。
    bool IsDashPanelBoostActive() const;

    // 被ダメージや解除パネルで、パネル加速だけを終える。
    void CancelDashPanelBoost();

    /// <summary>衝撃ゲートを壊せる通常攻撃またはコピー突進の最中か返します。</summary>
    bool IsImpactBreakActive() const;

    /// <summary>ピンクスライム固有のバウンド落下中か返します。</summary>
    /// <remarks>通常攻撃では反応しない能力専用ギミックの判定に使用します。</remarks>
    bool IsPinkBounceSlamImpactActive() const;

    // アクセス
    // --- 物理・姿勢 ---
    /// <summary>現在の移動速度を取得・設定します。</summary>
    using Character::SetVelocity;
    using Character::GetVelocity;

    /// <summary>落下復帰時の位置を取得・設定します。</summary>
    void SetRespawnPosition(const engine::Vector3& pos) { respawnPosition_ = pos; }

    engine::Vector3 GetRespawnPosition() const { return respawnPosition_; }

    /// <summary>チェックポイントを有効にし、復帰位置と対象名を保存します。</summary>
    void ActivateCheckpoint(const engine::Vector3& position, const std::string& checkpointObjectName = {});

    /// <summary>敵を生成せず、保存済みのコピー能力を直接適用します。</summary>
    /// <param name="enemyType">コピー元の敵種別。</param>
    /// <param name="unlimitedDuration">時間制限を設けない場合は true。</param>
    bool ApplyStoredCopy(const std::string& enemyType, bool unlimitedDuration = true);

    /// <summary>隔離エディターの能力プレビューに一フレーム分の入力を渡します。</summary>
    /// <remarks>通常のプレイヤーには適用しません。</remarks>
    void SetCopyPreviewInput(const PlayerCopyAbilityInput& input) {
        // 通常の入力を置き換えないよう、エディター内専用の個体にだけ受け付ける。
        if (IsEditorInternal()) {
            copyPreviewActive_ = true;
            copyPreviewInput_ = input;
        }
    }

    /// <summary>隔離プレビュー中のコピー能力を解除します。</summary>
    void ReleaseCopyPreview() {
        // 隔離された個体に限って、時間切れ以外の解除として始める。
        if (IsEditorInternal())
            BeginEnemyMorphRelease(false);
    }

    /// <summary>隔離プレビュー中の地面の高さを設定します。</summary>
    void SetCopyPreviewGroundHeight(float height) {
        // 隔離された個体だけが、シーンとは別の床のY座標を持つ。
        if (IsEditorInternal())
            copyPreviewGroundHeight_ = height;
    }

    /// <summary>隔離プレビューが所有する一時オブジェクトを追加します。</summary>
    /// <param name="object">所有権を移すオブジェクト。</param>
    void AddCopyPreviewObject(std::unique_ptr<engine::Object3D> object) {
        // 隔離された個体の場合にだけ、このプレビューが一時物の所有権を受け取る。
        if (IsEditorInternal())
            copyPreviewObjects_.push_back(std::move(object));
    }

    /// <summary>隔離プレビューが所有する一時オブジェクトを更新します。</summary>
    void StepCopyPreviewObjects(float deltaTime, float groundY);

    /// <summary>現在のコピー能力状態をエディター表示用の短い文字列で返します。</summary>
    const char* GetCopyAbilityStateLabel() const {
        return copyAbilityController_ ? copyAbilityController_->GetStateLabel() : "未コピー";
    }

    /// <summary>隔離プレビューで再生する攻撃IDを指定します。</summary>
    void SetCopyPreviewAttackId(const std::string& id) {
        // 隔離された個体で実行担当を用意できていれば、確認する攻撃を変更できる。
        if (IsEditorInternal() && copyAbilityController_)
            copyAbilityController_->SetPreviewAttackId(id);
    }

    /// <summary>隔離Actorの能力セッションを保存前の設定で準備します。</summary>
    void SetCopyPreviewProfile(const EnemyAttackProfile& profile) {
        // 隔離された個体と能力の実行担当が揃った場合だけ、編集中のプロファイルを試す。
        if (IsEditorInternal() && copyAbilityController_) {
            // 古い能力の一時的な表示と判定を片付け、同じ能力を編集値で作り直します。
            copyAbilityController_->Cancel(*this);
            copyAbilityController_->Activate(static_cast<std::int32_t>(enemyMorphType_), profile);
        }
    }

    /// <summary>王冠能力を解除します。</summary>
    void ClearCrownPower();

    /// <summary>Object3dが保持するEuler回転を返します。</summary>
    engine::Vector3 GetRotation() const { return engine::Object3D::GetRotation(); }

    /// <summary>表示モデル固有のY回転補正を返します。</summary>
    float GetVisualYawOffset() const;

    /// <summary>移動の基準になるY回転角をラジアンで返します。</summary>
    float GetMoveYaw() const;

    /// <summary>現在の前方向をワールド座標で返します。</summary>
    engine::Vector3 GetForwardDirection() const;

    // 鞭の起点・方向は発射時の姿勢とロックオン位置から求めます。
    engine::Vector3 GetWhipOrigin() const;
    engine::Vector3 GetWhipDirection() const;
    // 鞭の姿勢・描画・当たり判定で共用する調整値への参照を返す。
    const PlayerWhipSettings& GetWhipSettings() const { return whipSettings_; }
    void LoadWhipSettings();
    bool SaveWhipSettings() const;
    void DrawWhipEditor();
    // 鞭と同じ時計で計算した描画用姿勢を渡します。衝突形状は変更しません。
    void SetWhipBodyPose(const engine::Vector3& scale, const engine::Vector3& rotation, const engine::Vector3& shear = {}) {
        slimeAnimator_.SetWhipPose(scale, rotation, shear);
    }
    // 描画に渡す鞭の本体の拡縮・回転・せん断を返す。
    const engine::BodyAnimationClip::Sample& GetWhipBodyPose() const { return slimeAnimator_.GetWhipPose(); }
    float GetSlimePullProgress() const { return slimeAnimator_.GetPullProgress(); }
    void ClearWhipBodyPose();
    engine::Vector3 GetWhipVisualOrigin() const;
    std::shared_ptr<class PlayerWhipDeformer> AcquireWhipDeformer();
    // 鞭の描画物を参照する。寿命は動作側が管理する。
    void SetActiveWhipVisual(const std::weak_ptr<PlayerWhipVisual>& visual) { activeWhipVisual_ = visual; }
    void RefreshWhipVisual();
    // 操作状態から独立して、終了した鞭の描画だけを短時間保持します。
    void BeginWhipReturn(const std::shared_ptr<PlayerWhipVisual>& visual);
    void UpdateWhipReturn(float deltaTime);
    void CancelWhipReturn();
    // 描画終了の受け渡し待ちに保持している鞭か確認する。
    bool IsWhipReturnPending(const PlayerWhipVisual* visual) const { return pendingWhipReturn_.get() == visual; }
    void SetWhipReturnPose(const engine::BodyAnimationClip::Sample& pose) { slimeAnimator_.SetWhipReturnPose(pose); }

    /// <summary>通常移動と同じカメラ基準で、現在押している移動方向を返します。</summary>
    /// <remarks>操作制限中にも読めるため、攻撃中の方向転換に使用できます。</remarks>
    engine::Vector3 GetMoveInputDirection();

    PlayerAttackMovement GetAttackMovement() const {
        // 生存中で能力の実行担当がある場合は、その攻撃中の移動補正を返す。それ以外は補正なしとする。
        return !IsDead() && copyAbilityController_ ? copyAbilityController_->GetAttackMovement() : PlayerAttackMovement{};
    }

    /// <summary>水平面での進行向きをY回転のラジアン値で指定します。</summary>
    void SetMoveYaw(float yaw);

    /// <summary>Euler回転を設定し、内部のクォータニオンも同期します。</summary>
    void SetRotation(const engine::Vector3& r) {
        SetEulerAngles(r);
        SetQuaternion(engine::Math::EulerToQuaternion(r));
    }

    /// <summary>Y軸回転だけを更新し、内部のクォータニオンも同期します。</summary>
    void SetRotationY(float y) {
        engine::Vector3 rotation = GetRotation();
        rotation.y = y;
        SetRotation(rotation);
    }

    // --- 状態フラグ ---
    /// <summary>ロックオン状態を取得・設定します。</summary>
    void SetLockOn(bool isLockingOn) { isLockingOn_ = isLockingOn; }

    bool IsLockingOn() const { return isLockingOn_; }

    /// <summary>ロックオンする位置とその有効性を設定します。</summary>
    /// <remarks>敵のポインターは保持せず、位置だけを受け取ります。</remarks>
    void SetLockOnAimPoint(const engine::Vector3& point, bool valid) {
        lockOnAimPoint_ = point;
        lockOnAimValid_ = valid;
    }

    /// <summary>有効なロックオン位置があるか返します。</summary>
    bool HasLockOnAimPoint() const { return isLockingOn_ && lockOnAimValid_; }

    /// <summary>ロックオン位置を考慮した攻撃方向を返します。</summary>
    engine::Vector3 GetLockOnAttackDirection() const;

    /// <summary>プレイヤー入力の受付状態を取得・設定します。</summary>
    void SetIsControlActive(bool active) { isControlActive_ = active; }

    bool IsControlActive() const { return isControlActive_; }

    /// <summary>チュートリアル中の被害防止を有効または無効にします。</summary>
    void SetTutorialSafetyEnabled(bool enabled);

    /// <summary>チュートリアル中の被害防止が有効か返します。</summary>
    bool IsTutorialSafetyEnabled() const { return tutorialSafetyEnabled_; }

    /// <summary>チュートリアル中に保持した敵を投げる・吸収する操作の許可を設定します。</summary>
    void SetTutorialCarryActionPermissions(bool allowThrow, bool allowAbsorb);

    /// <summary>チュートリアル用の保持アクション状態を初期状態に戻します。</summary>
    void ResetTutorialCarryActionState();

    /// <summary>今回のプレイ中のジャンプ回数を取得・加算・リセットします。</summary>
    uint32_t GetJumpCount() const { return jumpCount_; }

    void IncrementJumpCount() { jumpCount_++; }

    void ResetJumpCount() { jumpCount_ = 0; }

    /// <summary>コンボ受付中の次の攻撃予約を設定します。</summary>
    void SetPendingAttack2(bool pending) { pendingAttack2_ = pending; }

    /// <summary>次の攻撃予約を読み取り、予約を消去します。</summary>
    /// <returns>消去前に予約があった場合は true。</returns>
    bool ConsumePendingAttack2() {
        bool v = pendingAttack2_;
        pendingAttack2_ = false;
        return v;
    }

    /// <summary>指定秒数のコンボ入力受付を開始します。</summary>
    void StartComboWindow(float duration);

    /// <summary>コンボ入力の受付時間内か返します。</summary>
    bool IsComboWindowActive() const;

    /// <summary>RunからAttackへ移る間の入力を指定秒数だけ記録します。</summary>
    void RecordAttackInput(float duration);

    /// <summary>状態開始時に攻撃入力バッファを使用したことを記録します。</summary>
    void MarkAttackBufferUsedForStateStart();

    /// <summary>有効な攻撃入力を一度だけ取り出します。</summary>
    /// <returns>未消費の攻撃入力があった場合は true。</returns>
    bool ConsumeBufferedAttackInput();

    // --- 外部システム参照 ---
    /// <summary>所有権を持たない入力管理と粒子システムへの参照を返します。</summary>
    engine::InputManager* GetInputManager() { return inputManager_; }

    engine::ParticleSystem* GetParticleSystem() { return particleSystem_; }

    /// <summary>設定済みのジャンプ力を返し、パラメーター自体が未設定のときだけ既定値を使う。</summary>
    float GetJumpPower() const { return GetParameters().has_value() ? GetParameters()->jumpPower : playerDefaults::kJumpPower; }

    /// <summary>設定済みの移動速度を返し、パラメーター自体が未設定のときだけ既定値を使う。</summary>
    float GetMoveSpeed() const { return GetParameters().has_value() ? GetParameters()->speed : playerDefaults::kMoveSpeed; }

    // 無敵フレーム (Invincibility) 管理
    /// <summary>被弾後・ダッシュ中の無敵状態をそれぞれ設定します。</summary>
    void SetDamageInvincible(bool inv);

    void SetDashInvincible(bool inv);

    /// <summary>ピンクガードの構えを設定します。構え自体は無敵を付与しません。</summary>
    void SetGuarding(bool guarding);

    /// <summary>攻撃元が正面のガード範囲内にあるか返します。</summary>
    bool CanGuardAttackFrom(const engine::Vector3& sourcePosition) const;

    /// <summary>ガード成功時の反動演出と蓄積をコピー能力へ通知します。</summary>
    void NotifyGuardedHit(const engine::Vector3& sourcePosition);

    /// <summary>能力回避用に攻撃判定を伴わない無敵時間を開始します。</summary>
    enum class EvasionFeedback { kBodyFlash, kPortalEdge };
    void StartEvasionInvincibility(float duration, EvasionFeedback feedback = EvasionFeedback::kBodyFlash);

    // 有効な被弾が確定したフレームに、現在の形態の被弾顔を短時間表示します。
    void StartHurtFace();

    /// <summary>被弾演出とノックバック、被弾後の無敵時間を開始します。</summary>
    /// <param name="knockbackDirection">吹き飛ばす方向。</param>
    /// <param name="invincibleDuration">無敵時間（秒）。</param>
    void StartDamageFeedback(const engine::Vector3& knockbackDirection, float invincibleDuration = 1.0f);

    /// <summary>感電演出を開始し、終了後に被弾無敵時間を適用します。</summary>
    void StartElectricShockFeedback(float duration = 0.78f, float invincibleDuration = 1.0f);

    /// <summary>チュートリアル保護または各無敵状態のいずれかが有効か返します。</summary>
    bool IsInvincible() const {
        return tutorialSafetyEnabled_ || isDamageInvincible_ || isDashInvincible_ || isEvasionInvincible_;
    }

    /// <summary>現在のHPを返します。未設定時は既定値を使用します。</summary>
    float GetHp() const { return GetParameters().has_value() ? GetParameters()->hp : 100.0f; }

    /// <summary>乗車型床の水平速度を記録し、ジャンプ時に一部を引き継ぎます。</summary>
    void SetPlatformMotion(const engine::Vector3& velocity);

    /// <summary>能力の爆風による水平速度を移動処理へ渡します。</summary>
    void SetAbilityAirImpulse(const engine::Vector3& velocity);

    /// <summary>最大HPを返します。未設定時は既定値を使用します。</summary>
    float GetMaxHp() const { return GetParameters().has_value() ? GetParameters()->maxHp : 100.0f; }

    /// <summary>チェックポイントなどで現在のHPを最大値まで回復します。</summary>
    void RestoreHpToFull();

    /// <summary>死亡してからの経過秒数を返します。</summary>
    float GetDeathTimer() const { return deathTimer_; }

    /// <summary>頭上に保持する敵を設定します。所有権は受け取りません。</summary>
    void SetCarriedEnemy(engine::Object3D* enemy);

    /// <summary>保持中の敵を離し、必要なら元の姿勢を復元します。</summary>
    void ReleaseCarriedEnemy(bool restorePose = true);

    /// <summary>保持中の敵への参照を返します。所有権は移しません。</summary>
    engine::Object3D* GetCarriedEnemy() const { return carriedEnemy_; }

    /// <summary>現在、敵のコピー能力に変身しているか返します。</summary>
    bool IsEnemyMorphed() const { return isEnemyMorphed_; }

    /// <summary>現在の変身先の敵種別を返します。</summary>
    EnemyMorphType GetEnemyMorphType() const { return enemyMorphType_; }

    /// <summary>ピンクスライムの姿に変身しているか返します。</summary>
    bool IsPinkSlimeMorphed() const;

    /// <summary>コピー能力の解除演出中か返します。</summary>
    bool IsEnemyMorphReleasing() const { return enemyMorphReleaseActive_; }

    /// <summary>コピー能力の解除演出の進行率を返します。</summary>
    float GetEnemyMorphReleaseRate() const;

#ifdef USE_IMGUI

    /// <summary>デバッグUIから、指定した敵の能力へ直接切り替えます。</summary>
    void DebugForceEnemyMorph(BaseEnemy* enemy);

    /// <summary>デバッグUIから現在の変身を解除します。</summary>
    void DebugClearEnemyMorph();

    /// <summary>デバッグ移動の前に、座標や操作を上書きする一時状態を解除します。</summary>
    void DebugPrepareForTeleport();
#endif

  protected:
    /// <summary>プレイヤー固有の実行状態をリプレイ用JSONへ保存します。</summary>
    void CaptureReplayCustomState(json& state) const override;

    /// <summary>リプレイ用JSONからプレイヤー固有の実行状態を戻します。</summary>
    void RestoreReplayCustomState(const json& state) override;

  private:
    // 移動・アクション状態・姿勢・通常攻撃・コピー能力の実行部品をPlayerが所有する。
    std::unique_ptr<PlayerMover> mover_;     // 移動処理の委譲先。
    PlayerWhipSettings whipSettings_;
    std::weak_ptr<PlayerWhipVisual> activeWhipVisual_;
    std::shared_ptr<PlayerWhipVisual> returningWhipVisual_;
    std::shared_ptr<PlayerWhipVisual> pendingWhipReturn_;
    std::shared_ptr<class PlayerWhipDeformer> whipDeformer_;
    std::unique_ptr<engine::IAnimationState> state_; // 現在のアクション状態。
    PlayerSlimeAnimator slimeAnimator_;
    PlayerGateReturnAnimation gateReturnAnimation_;
    std::unique_ptr<PlayerBaseCombatController> baseCombatController_;
    std::unique_ptr<PlayerCopyAbilityController> copyAbilityController_;

    // Editorでコピー能力を単独再生するときの有効状態と仮の地面高さ。
    bool copyPreviewActive_ = false;
    float copyPreviewGroundHeight_ = 0.0f;

    // 装飾を破棄するまで保持し、本体の描画専用姿勢を親行列として渡す。
    engine::Transform copyAdornmentAnchor_;
    // コピー能力中だけ表示する装飾Objectを所有する。
    std::unique_ptr<engine::Object3D> copyAdornment_;

    /// <summary>保持中の敵をカメラの向きへ投げ、処理の最後に運搬参照を解除する。</summary>
    void ThrowCarriedEnemy();

    // 攻撃接触のダメージと反応を処理する。normalは接触時のワールド座標系の法線。
    void ApplyContactDamage(engine::Object3D& other, std::uint32_t attribute, const engine::Vector3& normal);

    /// <summary>現在のコピー能力に付随する表示物を更新します。</summary>
    void UpdateCopyAdornment();
    // 現在の通常モデルに対応する被弾素材を準備し、形態変更時に古い表示を解除する。
    void PrepareHurtFaceModel();
    // 秒単位の経過時間で被弾顔を更新する。0秒では表示状態だけを同期する。
    void UpdateHurtFace(float deltaTime);

    // フレーム冒頭で被弾顔を進め、前フレームの接地通知を解除する。deltaTimeは秒。
    void ResetRidingNotifications(float deltaTime);
    // 接地した床から親へたどり、録画経路へ乗車状態を通知する。
    void NotifyRiding(engine::Object3D* ground, float deltaTime);
    // ジャンプを採取し、演出や停止中のプレビューが通常制御を代行する場合はfalse。
    bool PrepareControlFrame(float deltaTime);
    // 経過秒数が正のフレームで被弾・ガード・回避の残り時間を減らす。
    void UpdateControlTimers(float deltaTime);
    // 移動・鞭入力と状態を進め、HPと落下条件で状態を切り替える。
    void UpdateControlState(float deltaTime, bool hookTriggered);
    // このフレームの重力と接地を確定し、落下上限の一時変更を戻す。
    void UpdateMovementAndLanding(float deltaTime);
    // 感電・被弾・回避で表示する色や点滅を決める。
    void UpdateFrameDamageVisuals(float deltaTime);
    // 接地確定後の入力を通常攻撃・コピー能力・運搬中の技へ振り分ける。
    void ProcessCombatInput(float deltaTime, bool dashPanelDriving, bool hookTriggered, BaseEnemy* activeMorphSource);
    // 運搬中の敵と変身元の表示・能力を現在の状態に合わせる。
    void UpdateCarriedEnemyAndCopy(float deltaTime, BaseEnemy* activeMorphSource);
    // 本体姿勢を確定してから鞭とカメラに結果を反映する。
    void UpdateFrameAnimation(float deltaTime);
    // この演出が所有する描画差し替えだけを解除する。
    void ClearHurtFace();

    // プレビュー用入力と一時Object。実プレイの入力・Scene配置とは分離する。
    PlayerCopyAbilityInput copyPreviewInput_{};
    std::vector<std::unique_ptr<engine::Object3D>> copyPreviewObjects_;

    // 変身演出後に戻すためのプレイヤー基準倍率。
    engine::Vector3 managedBaseScale_ = {2.0f, 2.0f, 2.0f};

    // 入力と粒子システムはSceneが所有し、Playerは参照だけ借りる。
    engine::InputManager* inputManager_ = nullptr;
    engine::ParticleSystem* particleSystem_ = nullptr;

    // ロックオン位置は対象Objectの寿命と切り離して値として保持する。
    bool isLockingOn_ = false; // 敵をロックオンしているか。
    engine::Vector3 lockOnAimPoint_{}; // ロックオン対象へ向ける照準のワールド座標。
    bool lockOnAimValid_ = false; // 照準座標を利用できるフレームか。
    bool isControlActive_ = true; // 入力を受け付ける状態か。

    // ムービーなどから通常の移動アニメーションを一時上書きする設定。
    bool forcedSlimeAnimationModeActive_ = false;
    PlayerSlimeAnimator::Mode forcedSlimeAnimationMode_ = PlayerSlimeAnimator::Mode::kIdle;
    engine::Vector3 forcedSlimeAnimationDirection_{0.0f, 0.0f, 1.0f};

    // 砲台が座標を決める間だけ通常入力と接触を止め、途中で解除できるよう退避する。
    struct CannonRideState {
        bool active = false;
        bool savedControlActive = false;
        std::uint32_t savedCollisionAttribute = 0;
        std::uint32_t savedCollisionMask = 0;
        engine::Vector3 entryPosition{}; // 中断で戻る、乗り始めの足元座標。
        float entryYaw = 0.0f; // 通常の移動方向。ラジアン。
    };
    CannonRideState cannonRide_;
    bool suppressCannonJump_ = false; // 乗り降りに使った入力を次の通常更新に流さない。

    // ムービー中に操作・衝突を制限し、終了時の復元値を保存する。
    bool isCinematicLocked_ = false;
    bool cinematicSavedControlActive_ = true; // 演出に入る前の操作許可。演出終了時に復元する。
    uint32_t cinematicSavedCollisionAttribute_ = 0; // 演出で衝突を無効化する前の属性。
    uint32_t cinematicSavedCollisionMask_ = 0; // 演出で衝突を無効化する前のマスク。

    // チュートリアル中の被害防止と、保持した敵の投げ・吸収許可。
    bool tutorialSafetyEnabled_ = false;
    bool tutorialCarryThrowEnabled_ = true; // 練習手順から持ち運び中の投げ操作だけを許可・禁止する。
    bool tutorialCarryAbsorbEnabled_ = true; // 練習手順から持ち運び中の吸収操作だけを許可・禁止する。


    // 攻撃1終了後に次のクリックで攻撃2へつなげるための予約フラグ
    bool pendingAttack2_ = false;

    // コンボ予約・入力消費の状態は専用クラスだけが変更します。
    PlayerAttackInputBuffer attackInputBuffer_;

    // 複数の無敵理由を個別に管理し、解除時に本体・子パーツの色を戻す。
    bool isInvincible_ = false;
    engine::Vector4 savedColor_ = engine::colors::kWhite; // 無敵解除時に戻す色。

    // 子パーツの色を保存して、無敵解除時に復元する
    std::unordered_map<engine::Object3D*, engine::Vector4> childSavedColors_;

    // 被弾後・ダッシュ・回避の無敵と、無敵を伴わないピンクガードの構え。
    float damageCooldownTimer_ = 0.0f;
    float hurtFaceRemaining_ = 0.0f; // 被弾顔の残り秒数。
    engine::Model* hurtFaceBaseModel_ = nullptr; // 被弾モデルの対応を確認した通常モデル。
    engine::Model* hurtFaceModel_ = nullptr; // ModelManagerが所有する描画差し替え用モデル。
    bool hurtFaceIncludesBand_ = false; // 被弾モデルにコピー用装飾が含まれる場合は別描画を省く。
    float guardContactCooldownTimer_ = 0.0f; // ガード接触の再発生までの残り秒数。
    bool isDamageInvincible_ = false;
    bool isDashInvincible_ = false;
    bool isGuarding_ = false;
    float evasionInvincibleTimer_ = 0.0f; // 回避の無敵終了までの残り秒数。
    EvasionFeedback evasionFeedback_ = EvasionFeedback::kBodyFlash;
    bool isEvasionInvincible_ = false;

    // 被弾点滅の時計と、点滅開始前に表示されていた本体・子の状態。
    float invincibleBlinkTimer_ = 0.0f;
    bool damageBlinkVisibilityApplied_ = false; // 被弾点滅が本体の表示状態を上書きしているか。
    bool damageBlinkBodyVisible_ = true; // 点滅開始前に戻すための本体の表示状態。
    std::vector<bool> damageBlinkChildVisible_;
    float deathTimer_ = 0.0f; // 死亡してからの経過秒数。

    /// <summary>被弾無敵中の本体と子パーツの点滅を更新します。</summary>
    void UpdateDamageInvincibleBlinkVisibility();

    /// <summary>点滅前の本体と子パーツの表示状態を復元します。</summary>
    void RestoreDamageBlinkVisibility();

    /// <summary>感電中の停止、エフェクト、経過時間を更新します。</summary>
    void UpdateElectricShockFeedback(float deltaTime);

    /// <summary>感電演出を終了し、停止していた操作と姿勢を戻します。</summary>
    void EndElectricShockFeedback();

    /// <summary>感電を示すオーラ表示物を準備します。</summary>
    void InitializeElectricShockAuraEffect();

    /// <summary>感電オーラの位置と形状を更新します。</summary>
    void UpdateElectricShockAuraEffect(float deltaTime);

    /// <summary>感電オーラを非表示にします。</summary>
    void HideElectricShockAuraEffect();

    /// <summary>本体姿勢から感電オーラの中心と縦横の直径を算出します。</summary>
    void CalculateElectricShockAuraShape(engine::Vector3& center, float& horizontalDiameter, float& verticalDiameter) const;

    /// <summary>無敵状態に応じて本体と子パーツの色を更新します。</summary>
    void UpdateColor();

    // 落下復帰位置と初期姿勢。最初の更新時は配置値を基準として記録する。
    engine::Vector3 respawnPosition_ = engine::Vector3::kZero;
    engine::Vector3 baseRotation_ = engine::Vector3::kZero; // 初期回転。モデル姿勢補正にも使う。
    bool isFirstUpdate_ = true;

    // 有効なチェックポイントのObject名と、その時点のコピー能力。
    bool checkpointActivated_ = false;
    std::string checkpointObjectName_;
    std::string checkpointMorphEnemyType_;

    // フックの狙い位置を示す補助ObjectをPlayerが所有する。
    std::unique_ptr<engine::Object3D> hookMarker_;

    // 保持中の敵と照準先は非所有参照。保持前の姿勢は解放時の復元値。
    engine::Object3D* carriedEnemy_ = nullptr;
    // 運搬中の揺れの経過秒。同じPlayerの再取得では位相を引き継ぐ。
    float carryStruggleSeconds_ = 0.0f;
    engine::Vector3 carriedEnemyBaseScale_ = {1.0f, 1.0f, 1.0f};
    engine::Vector3 carriedEnemyBaseRotation_ = engine::Vector3::kZero;
    engine::Quaternion carriedEnemyBaseQuaternion_ = {0.0f, 0.0f, 0.0f, 1.0f};
    bool carriedEnemyBaseQuaternionMaster_ = true; // 運搬前の敵の回転方式。手放した際の復元に使う。
    bool hasCarriedEnemyBaseScale_ = false;
    engine::Object3D* aimTargetObject_ = nullptr;

    // コピー元の敵は借用し、能力種別・制限時間・経過時間をPlayerが管理する。
    EnemyMorphType enemyMorphType_ = EnemyMorphType::kNone;
    BaseEnemy* enemyMorphSource_ = nullptr;
    bool isEnemyMorphed_ = false;
    bool enemyMorphHasTimeLimit_ = true; // コピー形態に時間制限を設けるか。
    float enemyMorphTimer_ = 0.0f;
    float enemyMorphDuration_ = 5.0f;
    float enemyMorphEffectTimer_ = 0.0f;
    float enemyMorphVisualTimer_ = 0.0f;

    // 解除演出の段階フラグと、破裂粒子・色・姿勢の補間に使う時計。
    bool enemyMorphReleaseActive_ = false;
    bool enemyMorphReleaseBurstStarted_ = false;
    bool enemyMorphReleaseExpired_ = false;

    float enemyMorphReleaseTimer_ = 0.0f;
    float enemyMorphReleaseDuration_ = 0.42f;
    float enemyMorphReleaseBurstTime_ = 0.11f;
    float enemyMorphReleaseParticleTimer_ = 0.0f;

    engine::Vector3 enemyMorphReleasePlayerScale_ = {1.0f, 1.0f, 1.0f};
    engine::Vector3 enemyMorphReleaseVisualScale_ = {0.5f, 0.5f, 0.5f};

    engine::Vector3 enemyMorphReleaseStartPosition_ = engine::Vector3::kZero;
    engine::Vector3 enemyMorphReleaseDirection_ = {0.0f, 0.0f, -1.0f};

    engine::Vector4 enemyMorphReleaseTint_ = {1.0f, 1.0f, 1.0f, 1.0f};

    // 解除中だけ表示する一時Objectを所有する。
    std::unique_ptr<engine::Object3D> enemyMorphReleaseVisual_;

    // 感電中の停止時間、粒子間隔、終了後の無敵時間を別々に保持する。
    float electricShockFeedbackTimer_ = 0.0f;
    float electricShockFeedbackEmitTimer_ = 0.0f;
    float electricShockFeedbackTotalDuration_ = 0.0f;
    float electricShockPendingInvincibleDuration_ = 0.0f;
    bool electricShockControlLocked_ = false;
    bool electricShockWasControlActive_ = true;
    engine::Vector3 electricShockLockedPosition_ = engine::Vector3::kZero;
    engine::Vector3 electricShockBaseScale_ = {1.0f, 1.0f, 1.0f};
    engine::Vector3 electricShockBaseRotation_ = engine::Vector3::kZero;

    // 感電中にPlayerへ追従するオーラの表示Object。
    std::unique_ptr<engine::EffectObject3D> electricShockAuraEffect_;

    // 変身前のモデル・画像・アニメーション・色を保存し、解除時に戻す。
    std::string savedMorphModelName_;
    std::string savedMorphTexturePath_;
    std::string savedMorphAnimName_;
    bool savedMorphAnimLoop_ = true;
    engine::Vector4 savedMorphColor_ = engine::colors::kWhite;
    engine::Vector3 savedMorphScale_ = {1.0f, 1.0f, 1.0f};
    engine::MaterialType savedMorphMaterialType_ = engine::MaterialType::kStandard;
    float savedMorphEmissive_ = 1.0f;
    engine::Vector4 enemyMorphTint_ = {1.0f, 1.0f, 1.0f, 1.0f};
    std::vector<bool> savedMorphChildVisible_;
    bool savedMorphSourceVisible_ = true;

    // 吸収演出が完了するまで、コピー候補の敵と元の姿勢を借用・保存する。
    BaseEnemy* pendingAbsorbEnemy_ = nullptr;
    EnemyMorphType pendingAbsorbType_ = EnemyMorphType::kNone;
    engine::Vector3 pendingAbsorbEnemyBaseScale_ = {1.0f, 1.0f, 1.0f};
    engine::Vector3 pendingAbsorbEnemyStartPos_ = engine::Vector3::kZero;
    engine::Vector4 pendingAbsorbTint_ = {1.0f, 1.0f, 1.0f, 1.0f};
    engine::Vector4 pendingAbsorbPlayerBaseColor_ = engine::colors::kWhite;

    // 吸収演出の経過秒数と粒子発生間隔。
    float absorbEffectTimer_ = 0.0f;
    float absorbEffectEmitTimer_ = 0.0f;
    bool absorbEffectActive_ = false;

    // コピー能力の開始、更新、解除。元の姿と敵モデルの表示状態を復元します。
    /// <summary>対象の敵からコピー能力を取得し、変身の開始処理を行います。</summary>
    void StartEnemyMorph(BaseEnemy* enemy);

    /// <summary>変身前のモデル、色、姿勢とコピー元の表示状態を保存します。</summary>
    void SaveEnemyMorphBaseAppearance(bool sourceVisible);

    /// <summary>進行方向を適用して変身開始を確定します。</summary>
    void CompleteEnemyMorphStart(float moveYaw);

    /// <summary>変身開始時の粒子と光の演出を発生させます。</summary>
    void EmitEnemyMorphStartEffects();

    /// <summary>コピー能力の残り時間と変身中の表示を更新します。</summary>
    void UpdateEnemyMorph(float deltaTime);

    /// <summary>コピー能力の解除演出を開始します。</summary>
    /// <param name="expired">時間切れによる解除の場合は true。</param>
    void BeginEnemyMorphRelease(bool expired);

    /// <summary>解除演出を進め、完了時に元の姿へ戻します。</summary>
    void UpdateEnemyMorphRelease(float deltaTime);

    /// <summary>解除演出の瞬間的な粒子を一度だけ発生させます。</summary>
    void EmitEnemyMorphReleaseBurst();

    /// <summary>保存していたプレイヤーとコピー元の見た目を復元します。</summary>
    void RestoreEnemyMorphAppearance();

    /// <summary>変身解除演出の一時状態を初期化します。</summary>
    void ResetEnemyMorphRelease();

    /// <summary>進行中の変身を取り消し、保存済みの姿を復元します。</summary>
    void CancelEnemyMorph();

    /// <summary>指定した敵に吸い込み演出が必要か判定します。</summary>
    bool ShouldPlayAbsorbEffect(BaseEnemy* enemy) const;

    /// <summary>対象の可視状態を退避し、吸い込み演出を開始します。</summary>
    void BeginAbsorbEffect(BaseEnemy* enemy);

    /// <summary>吸い込み対象の移動と演出時間を更新します。</summary>
    void UpdateAbsorbEffect(float deltaTime);

    /// <summary>吸い込み演出を完了させ、コピー能力の取得へ進めます。</summary>
    void FinishAbsorbEffect();

    /// <summary>吸い込み演出を取り消し、必要なら対象の表示を復元します。</summary>
    void CancelAbsorbEffect(bool restoreEnemy);

    /// <summary>変身モデル固有のY回転補正を返します。</summary>
    float GetEnemyMorphModelYawOffset() const;

    /// <summary>敵の種別名をリプレイ互換の変身種別へ変換します。</summary>
    EnemyMorphType ResolveEnemyMorphType(const std::string& enemyType) const;

    /// <summary>変身種別に対応する色を返します。</summary>
    engine::Vector4 GetEnemyMorphTint(EnemyMorphType type) const;

    /// <summary>現在の変身種別に対応する敵種別名を返します。</summary>
    std::string GetEnemyTypeForCurrentMorph() const;

    /// <summary>チェックポイント復帰用に現在のコピー能力を保存します。</summary>
    void RefreshCheckpointMorphSnapshot();

  public:
    /// <summary>フック位置を示す補助オブジェクトを返します。所有権は移しません。</summary>
    engine::Object3D* GetHookMarker() const { return hookMarker_.get(); }

  private:
    // ジャンプ回数を必要とするギミック・実績向けの通算値。
    uint32_t jumpCount_ = 0;
};
