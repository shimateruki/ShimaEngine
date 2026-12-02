#pragma once
#include "BaseEnemy.h"

// 基礎変身の見本になる、溜めジャンプから急降下を行うピンクスライム。
// 関連：BaseEnemyの標的情報と接触処理を使い、歩行と跳躍の判断を行う。
// 主な入口：Initialize / Update
class EnemySlime : public BaseEnemy {
  public:
    /// 基本スライムのモデル、当たり判定、攻撃状態を初期化する。
    void Initialize(engine::Object3DCommon* common, const std::string& modelName) override;

    /// 徘徊から急降下、着地回復までの行動を進める。
    void Update(float deltaTime) override;

    /// 現在の配置設定を引き継ぐ基本スライムを生成する。
    std::unique_ptr<engine::Object3D> Clone() const override;

    /// 配置側で指定した大きさを攻撃演出の基準として反映する。
    void ApplyManagedScale(const engine::Vector3& scale) override;

    /// デバッグ表示向けに現在の攻撃段階名を返す。
    const char* GetDebugMoveStateName() const;

  private:
    /// 本体との接触で与えるダメージを返す。
    float GetBodyAttackDamage() const override;

    // 徘徊から溜め、上昇、急降下、着地へ進む攻撃状態です。
    enum class MoveState {
        kWander,
        kCharge,
        kRise,
        kDive,
        kRecover,
    };

    /// 通常行動を停止する状態を処理し、このフレームの処理が済んだ場合は true を返す。
    bool UpdateInactiveState(float deltaTime);

    /// 標的情報を確定し、発見演出と各行動への振り分けを行う。
    void UpdateMoveState(float deltaTime);

    /// 待機・溜め中の接地と射程を見て、方向と水平距離を次の行動へ渡す。
    void UpdateGroundMovement(float deltaTime, const engine::Vector3& direction, float distance, bool canDiveAtTarget);

    // 移動・攻撃の切り替えと、対象への平面方向を計算します。
    /// 未設定なら現在の大きさをアニメーションの基準として記録する。
    void EnsureBaseScale();

    /// 対象への水平移動方向を返し、必要なら距離も書き出す。
    engine::Vector3 GetTargetPlanarDirection(float* outDistance = nullptr) const;

    /// 現在向いている水平方向を返す。
    engine::Vector3 GetFacingPlanarDirection() const;

    /// 指定方向へ turnRate に応じて向きを変える。
    void FaceDirection(const engine::Vector3& direction, float turnRate);

    /// 徘徊と次のジャンプ開始条件を評価する。
    void UpdateWander(float deltaTime);

    /// 溜め状態の時間と対象方向を更新する。
    void UpdateCharge(float deltaTime, const engine::Vector3& direction, float distance);

    /// 上昇に使う進行方向と初期速度を設定する。
    void BeginRise(const engine::Vector3& direction);

    /// ジャンプの上昇段階を進める。
    void UpdateRise(float deltaTime);

    /// 対象方向へ急降下する段階を開始する。
    void BeginDive(const engine::Vector3& direction, float distance);

    /// 着地時は硬直へ移り、空中では急降下の追尾と加速を進める。
    void UpdateDive(float deltaTime);

    /// 着地後の硬直と見た目の回復を開始する。
    void BeginLandingRecovery();

    /// 硬直終了まで着地演出を更新する。
    void UpdateLandingRecovery(float deltaTime);

    // 予備動作、飛行、着地の演出は判定処理と独立して発生させます。
    void SpawnChargePulseEffect(float deltaTime, float chargeRate);

    // 地面の小石は独立した間隔で発生させ、輪の演出と同時に大量生成しない。
    void SpawnChargeDebrisEffect(float deltaTime, float chargeRate);

    // 本体の周囲に回転する軌跡を配置し、中心へ向く姿勢を毎回計算する。
    void SpawnChargeVortexEffect(float deltaTime, float chargeRate);

    // 地面から離れる瞬間だけ、足元に蹴り出しの輪を置く。
    void SpawnLaunchEffect();

    // 上昇の頂点で視線を集め、落下攻撃への切り替わりを見せる。
    void SpawnApexEffect();

    // 移動方向の後方へ一定間隔で軌跡を出し、突進が進むほど長くする。
    void SpawnDiveTrailEffect(float deltaTime);

    // 床の破片・輪と本体の閃光を同じ着地点から発生させる。
    void SpawnLandingEffect();

    /// 現在の攻撃段階に合わせて伸縮と回転を反映する。
    void ApplySlimeAnimation(float deltaTime);

    /// 見た目の変形と傾きを初期状態に戻す。
    void ResetVisualPose();

    /// 接地した見た目が地面から浮かないための位置補正を求める。
    engine::Vector3 CalculateGroundedVisualOffset(const engine::Vector3& visualScale) const;

    /// 急降下中の伸縮と傾きに応じた位置補正を求める。
    engine::Vector3 CalculateDiveVisualOffset(const engine::Vector3& visualScale, const engine::Vector3& visualRotation) const;

  private:
    // 各攻撃フェーズの時刻と、現在の飛行方向を保持します。
    MoveState moveState_ = MoveState::kWander;

    float jumpTimer_ = 0.0f; // 跳躍の段階切替に使う経過秒数。
    float idleTimer_ = 0.0f; // 待機中の見た目に使う経過秒数。

    float chargeTimer_ = 0.0f;
    float riseTimer_ = 0.0f;
    float diveTimer_ = 0.0f;

    float chargeEffectTimer_ = 0.0f;
    float chargeDebrisTimer_ = 0.0f;
    float chargeVortexTimer_ = 0.0f;

    float diveTrailTimer_ = 0.0f;

    float recoverTimer_ = 0.0f;
    float landingSquashTimer_ = 0.0f; // 着地時の潰れまでの残り秒数。

    float diveSpeed_ = 0.0f;
    engine::Vector3 diveDirection_ = {0.0f, 0.0f, 1.0f};

    engine::Vector3 baseScale_ = {2.0f, 2.0f, 2.0f};
    engine::Vector3 visualScale_ = {1.0f, 1.0f, 1.0f};
    engine::Vector3 visualScaleVelocity_ = engine::Vector3::kZero;

    engine::Vector3 visualRotation_ = engine::Vector3::kZero;
    engine::Vector3 visualRotationVelocity_ = engine::Vector3::kZero;

    bool hasBaseScale_ = false;
    bool attackWarningTriggered_ = false;
};
