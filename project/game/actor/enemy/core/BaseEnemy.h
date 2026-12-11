#pragma once
#include "Character.h"
#include "game/actor/enemy/combat/AttackTelegraph.h"
#include "game/actor/enemy/combat/EnemyAttackProfile.h"
#include <cstdint>
#include <memory>
#include <cstddef>

namespace engine { class BaseScene; }
namespace engine { class ParticleSystem; }

// 敵固有の移動・攻撃姿勢へ最後に重ねる、短い被弾リアクションの見た目です。
// scaleは倍率、rotationとoffsetはローカル空間の加算値です。
struct EnemyVisualReactionPose {
    engine::Vector3 scale = {1.0f, 1.0f, 1.0f};
    engine::Vector3 rotation = engine::Vector3::kZero;
    engine::Vector3 offset = engine::Vector3::kZero;
    float weight = 0.0f;
};

// BaseEnemyは、敵共通の追跡対象、徘徊、被弾、投げ物理、撃破演出を持つ基底クラスです。
// 関連：Characterの移動に、標的・HP・攻撃定義・予告を加え、固有AIは派生クラスが実装する。
// 主な入口：Initialize / Update / OnCollision
class BaseEnemy : public Character {
    friend class EnemyAttackAction; // 共通攻撃部品からも、派生AIと同じ予告表示を操作できる。

  public:
    /// <summary>敵固有のリソースを破棄できるよう、派生型を通じて破棄する。</summary>
    virtual ~BaseEnemy() = default;

    /// <summary>敵共通のモデル、Collider、色、攻撃予兆を初期化する。</summary>
    virtual void Initialize(engine::Object3DCommon* common, const std::string& modelName);

    /// <summary>被弾タイマー、投げ物理、撃破演出など敵共通の状態を進める。</summary>
    virtual void Update(float deltaTime) override;

    /// <summary>敵本体と共通の表示物をライト情報付きで描画する。</summary>
    void Draw(ID3D12Resource* pointLightResource, ID3D12Resource* spotLightResource) override;

    /// <summary>床の不透明描画後に攻撃予兆を重ねて描画する。</summary>
    void DrawAttackTelegraph(ID3D12Resource* pointLightResource, ID3D12Resource* spotLightResource);

    /// <summary>弾、地形、プレイヤーとの接触に応じた共通処理を行う。</summary>
    /// <returns>衝突を処理した場合はtrue。</returns>
    virtual bool OnCollision(engine::Object3D* other) override;

    /// <summary>追跡と攻撃の対象を借用する。切替時はボスの交戦状態を解除する。</summary>
    void SetTarget(engine::Object3D* target) {
        // 標的が同じ場合は、検知距離内で確定したボスの交戦状態を維持する。
        if (target_ != target) {
            bossTargetEngaged_ = false;
        }
        target_ = target;
    }

    /// <summary>生成・復元後に、シーンのプレイヤーを追跡対象として接続する。</summary>
    /// <remarks>召喚する敵の追加設定は派生側で行う。</remarks>
    virtual void BindSceneSpawnContext(engine::BaseScene* scene);

    /// <summary>休眠中は通常AIと重力を進めず、攻撃予兆を解除する。衝突属性自体は変更しない。</summary>
    void SetDormant(bool dormant);

    /// <summary>敵が休止中か返す。</summary>
    bool IsDormant() const { return isDormant_; }

    /// <summary>ワールド単位の検知距離を取得・設定し、発見演出にも使う。</summary>
    void SetDetectionRange(float range) {
        detectionRange_ = range;
        noticeDetectionRange_ = range;
    }

    float GetDetectionRange() const { return detectionRange_; }

    /// <summary>運搬開始時は投げ物理・警戒・接触を止め、解除時には通常の衝突設定へ戻す。</summary>
    virtual void SetCarried(bool isCarried);

    /// <summary>プレイヤーに保持されているか返す。</summary>
    bool IsCarried() const { return isCarried_; }

    /// <summary>ワールド空間の初速度を受け取り、投げ物理状態へ移る。</summary>
    virtual void BeginThrown(const engine::Vector3& initialVelocity);

    /// <summary>投げ物理が進行中か返す。</summary>
    bool IsThrownPhysics() const { return isThrownPhysics_; }

    /// <summary>撃破時の消滅演出が進行中か返す。</summary>
    bool IsDefeatEffectPlaying() const { return isDefeatEffectPlaying_; }

    /// <summary>休眠・運搬・投げ復帰・撃破などを除き、現在の体当たり威力を0以上で返す。</summary>
    float GetActiveBodyAttackDamage() const;

    /// <summary>フック命中後の持ち運びを拒否する敵はtrueを返す。</summary>
    virtual bool IsPullImmune() const { return false; }

    /// <summary>DamageEventを受けた敵に、攻撃方向に応じた潰れと反発を開始する。</summary>
    void PlayDamageReaction(engine::Object3D* attacker, const engine::Vector3& knockbackVelocity, float damage);

    /// <summary>被弾リアクションの現在の強さを返す。</summary>
    float GetDamageReactionWeight() const;

    /// <summary>保持中のプレイヤーから敵固有の能力を発動する。</summary>
    /// <remarks>playerの所有権は移さない。</remarks>
    virtual void ExecuteAbility(class Player* player);

    /// <summary>プレイヤーに保持されている間の能力を更新する。</summary>
    /// <param name="deltaTime">前フレームからの経過秒数。</param>
    virtual void UpdateCarriedAbility(class Player* player, float deltaTime);

    /// <summary>現在の敵種別に対応する攻撃プロファイルを再読み込みする。</summary>
    /// <param name="errorMessage">失敗理由を受け取る任意の出力先。</param>
    /// <returns>読み込みに成功した場合はtrue。</returns>
    bool ReloadAttackProfile(std::string* errorMessage = nullptr);

    /// <summary>現在適用中の攻撃プロファイルを返す。</summary>
    const EnemyAttackProfile& GetAttackProfile() const { return attackProfile_; }

    /// <summary>隔離プレビューの攻撃プロファイルを設定する。</summary>
    /// <remarks>通常の敵Actorへの未保存データの注入は拒否する。</remarks>
    void SetEditorPreviewProfile(const EnemyAttackProfile& profile) {
        // 未保存の設定を本番の敵へ適用しないよう、エディター内部の隔離個体だけを書き換える。
        if (IsEditorInternal())
            attackProfile_ = profile;
    }

  protected:
    /// <summary>本体を使った攻撃の威力を返す。既定では攻撃しない。</summary>
    virtual float GetBodyAttackDamage() const { return 0.0f; }

    /// <summary>敵固有の実行状態をリプレイ用JSONへ書く。</summary>
    void CaptureReplayCustomState(json& state) const override;

    /// <summary>リプレイ用JSONから敵固有の実行状態を戻す。</summary>
    void RestoreReplayCustomState(const json& state) override;

    /// <summary>スポーン位置を基準に選んだ徘徊目標へ向かう速度を計算する。</summary>
    engine::Vector3 CalculateWanderVelocity(float deltaTime, float moveSpeed, float radiusScale = 0.65f,
                                    float verticalOffset = 0.0f, bool includeVertical = false);

    /// <summary>現在の徘徊目標をワールド座標で返す。</summary>
    engine::Vector3 GetWanderTargetPosition(float deltaTime, float radiusScale = 0.65f, float verticalOffset = 0.0f);

    /// <summary>徘徊の原点を現在位置へ取り直す。</summary>
    void ResetWanderOrigin();

    /// <summary>投げ物理または回転復帰中で、敵固有AIを止める必要があるか返す。</summary>
    bool IsThrowRecovering() const {
        return throwRecoveryTimer_ > 0.0f || isThrownPhysics_ || isThrowRotationRecovering_;
    }

    /// <summary>HPが尽きた敵に共通の撃破演出を適用するか返す。</summary>
    bool ShouldHandleDefeatEffect() const;

    /// <summary>円形の攻撃予兆を共通のAttackTelegraphへ表示する。</summary>
    void ShowAttackTelegraphCircle(const engine::Vector3& center, float radius, float progress, const engine::Vector4& color);

    /// <summary>指定テクスチャの円形デカール予兆を表示する。</summary>
    void ShowAttackTelegraphDecalCircle(const engine::Vector3& center, float radius, float progress, const engine::Vector4& color,
                                        const std::string& texturePath);

    /// <summary>中心・方向・長さ・幅から線形の攻撃予兆を表示する。</summary>
    void ShowAttackTelegraphLine(const engine::Vector3& center, const engine::Vector3& direction, float length, float width,
                                 float progress, const engine::Vector4& color);

    /// <summary>始点と方向から扇形の攻撃予兆を表示する。</summary>
    void ShowAttackTelegraphCone(const engine::Vector3& origin, const engine::Vector3& direction, float length, float startWidth,
                                 float endWidth, float progress, const engine::Vector4& color);

    /// <summary>複数の着弾位置に円形予兆を表示する。</summary>
    /// <param name="centers">centerCount個の中心座標。</param>
    void ShowAttackTelegraphImpactAreas(const engine::Vector3* centers, std::size_t centerCount, float radius, float progress,
                                        const engine::Vector4& color);

    /// <summary>視認性を高めた複数着弾位置の予兆を表示する。</summary>
    void ShowAttackTelegraphReadableImpactAreas(const engine::Vector3* centers, std::size_t centerCount, float radius,
                                                float progress, const engine::Vector4& color);

    /// <summary>指定本数と間隔で扇状のレーン予兆を表示する。</summary>
    void ShowAttackTelegraphLaneFan(const engine::Vector3& origin, const engine::Vector3& direction, float length, float width,
                                    std::int32_t laneCount, float lateralSpacing, float angleStep, float progress,
                                    const engine::Vector4& color);

    /// <summary>攻撃予兆の開始合図を指定色で発生させる。</summary>
    void TriggerAttackTelegraphCue(const engine::Vector4& color = {1.0f, 0.05f, 0.02f, 1.0f});

    /// <summary>表示中の攻撃予兆を消す。</summary>
    void HideAttackTelegraph();

    /// <summary>固有AIが測った距離から発見を判定する。経過時間と見失いは共通の Update() が扱う。</summary>
    /// <returns>リアクション中に通常AIを止める必要がある場合はtrue。</returns>
    bool UpdateNoticeReaction(float deltaTime, float targetDistance, float detectRange, const engine::Vector3& targetDirection);

    /// <summary>標的が検知範囲へ入ったら交戦を記録する。同じ標的と交戦中は距離で状態を解除しない。</summary>
    void UpdateBossTargetEngagement(float targetDistance);

    /// <summary>ボスがターゲットと交戦中か返す。</summary>
    bool IsBossTargetEngaged() const { return bossTargetEngaged_; }

    /// <summary>進行中の発見・見失いリアクションを中断する。</summary>
    void CancelNoticeReaction();

    /// <summary>撃破時のコインを生成する。</summary>
    void SpawnDefeatCoinDrops();

    /// <summary>攻撃IDに対応する定義を返す。未登録のIDには寿命が固定の既定定義を返す。</summary>
    const EnemyAttackDefinition& GetAttackDefinition(const std::string& attackId) const;

    /// <summary>現在の被弾リアクション姿勢を返す。</summary>
    EnemyVisualReactionPose GetDamageReactionPose() const;

    /// <summary>被弾リアクションを指定の姿勢と任意の位置オフセットへ重ねる。</summary>
    void ApplyDamageReactionPose(engine::Vector3& scale, engine::Vector3& rotation, engine::Vector3* offset = nullptr,
                                 float intensity = 1.0f) const;

    /// <summary>被弾色や姿勢の経過時間を更新する。</summary>
    void UpdateDamageFeedbackTimers(float deltaTime);

    /// <summary>伸縮前の球半径を、目標の接触半径と本体のローカル倍率から計算して設定する。</summary>
    void SetWorldCollisionRadiusForLocalScale(float worldRadius);

    // 生存していて休眠・運搬・撃破演出中でもない個体で、被弾リアクションの最初の0.18秒だけ真。プリズムの別描画の目にも使う。
    bool IsHurtFaceActive() const;

    /// <summary>高速落下が地面に当たった瞬間の敵固有処理を行う。</summary>
    virtual void OnSlamImpact(const engine::Vector3& impactPosition, float impactSpeed);

    /// <summary>派生AIが利用する共通状態を読み取る。</summary>
    engine::Object3D* GetTarget() const { return target_; }
    float GetDamageCooldown() const { return damageCooldownTimer_; }
    void SetDamageCooldown(float seconds) { damageCooldownTimer_ = seconds; }
    const engine::Vector4& GetDefaultColor() const { return defaultColor_; }
    void SetDefaultColor(const engine::Vector4& color) { defaultColor_ = color; }
    float GetThrowRecoveryTime() const { return throwRecoveryTimer_; }
    void SetThrowRecoveryTime(float seconds) { throwRecoveryTimer_ = seconds; }

    /// <summary>既存AIの対象復元用。交戦状態のリセットは行わない。</summary>
    void RestoreAITarget(engine::Object3D* target) { target_ = target; }
private:

    engine::Object3D* target_ = nullptr;       // 追いかける対象。基本的にはプレイヤー。
    float detectionRange_ = 20.0f;     // ターゲットを検知して攻撃AIへ入る距離。
    float damageCooldownTimer_ = 0.0f; // 連続ヒットを防ぐ短い無敵時間。
    EnemyAttackProfile attackProfile_;
    engine::Vector4 defaultColor_ = engine::colors::kWhite; // 被弾演出後に戻す基準色。
    bool isCarried_ = false;
    float throwRecoveryTimer_ = 0.0f; // 投げられた後の復帰までの残り秒数。

  private:
    // 自分が入れた被弾用モデルだけを解除し、別の描画上書きは保持する。
    void ClearHurtFaceModel();
    float colorResetTimer_ = 0.0f; // 被弾時の赤色を元に戻すタイマー。
    bool isDormant_ = false; // 配置を残したままAIと戦闘反応を待機させる。
    bool isThrownPhysics_ = false; // 投げ飛ばされた速度・角速度を通常AIより優先している状態。

    enum class NoticeReactionKind : uint8_t {
        kNone = 0,
        kDetected,
        kLost,
    };

    /// <summary>徘徊の基準位置を現在位置から保存する。</summary>
    void CaptureWanderOrigin();

    /// <summary>徘徊の半径と高さから次の目標地点を選ぶ。</summary>
    void PickWanderTarget(float radiusScale, float verticalOffset);

    /// <summary>個体の徘徊乱数を一段進め、0以上1未満の値を返す。</summary>
    float NextWanderRandom();

    /// <summary>基準半径へ倍率を適用した徘徊半径を返す。</summary>
    float GetWanderRadius(float radiusScale) const;

    /// <summary>投げられた敵の移動、衝突、回転を更新する。</summary>
    void UpdateThrownPhysics(float deltaTime);

    /// <summary>投げ物理中の接触を属性別に処理する。</summary>
    void HandleThrownCollision(const engine::CollisionInfo& info, uint32_t attribute);

    /// <summary>投げ物理を終了し、必要な回転復帰へ移る。</summary>
    void EndThrownPhysics();

    /// <summary>投げ終わった敵の通常姿勢への復帰を開始する。</summary>
    void StartThrowRecovery();

    /// <summary>投げ後の回転復帰と待機時間を進める。</summary>
    void UpdateThrowRecovery(float deltaTime);

    // NavAgentが利用できる敵の水平速度を、速さと鉛直成分を保って経路方向へ補正する。
    void ApplyNavigationSteering(float deltaTime);

    /// <summary>高速で地面に当たった地点へ着地演出を出す。</summary>
    void SpawnSlamImpactEffect(const engine::Vector3& impactPosition, float impactSpeed);

    /// <summary>着地点周辺の対象へ衝撃ダメージを与える。</summary>
    void DamageSlamTargets(const engine::Vector3& impactPosition, float impactSpeed);

    /// <summary>発見または見失いのリアクションを開始する。</summary>
    void BeginNoticeReaction(NoticeReactionKind kind);

    /// <summary>発見リアクションを終え、必要なら元の見た目へ戻す。</summary>
    void EndNoticeReaction(bool restoreVisual = true);

    /// <summary>敵の発見状態を示すマークを必要に応じて生成する。</summary>
    void EnsureNoticeMarkObject();

    /// <summary>リアクション種別に合わせて発見マークを設定する。</summary>
    void ConfigureNoticeMarkForReaction();

    /// <summary>検知距離に応じてターゲットへの警戒状態を更新する。</summary>
    void UpdateNoticeAwareness(float deltaTime);

    /// <summary>発見・見失いリアクション中の姿勢を更新する。</summary>
    void UpdateNoticeReactionAnimation(float deltaTime);

    /// <summary>リアクション進行率に合わせて発見マークを更新する。</summary>
    void UpdateNoticeMark(float deltaTime, float progress);

    /// <summary>撃破時の縮小、色変化、粒子演出を開始する。</summary>
    void BeginDefeatEffect();

    /// <summary>撃破演出と、終了後の削除準備を進める。</summary>
    void UpdateDefeatEffect(float deltaTime);

    /// <summary>撃破開始時の粒子を発生させる。</summary>
    void SpawnDefeatStartParticles();

    /// <summary>撃破演出が続く間の粒子を発生させる。</summary>
    void SpawnDefeatLoopParticles();

    /// <summary>現在のシーンが使う粒子システムを返す。利用できなければnullptr。</summary>
    engine::ParticleSystem* GetCurrentParticleSystem() const;

    engine::Vector3 wanderOrigin_ = engine::Vector3::kZero;
    engine::Vector3 wanderTarget_ = engine::Vector3::kZero;

    float wanderWaitTimer_ = 0.0f; // 徘徊の待機までの残り秒数。
    float wanderRetargetTimer_ = 0.0f; // 徘徊先の再選択までの残り秒数。

    uint32_t wanderSeed_ = 0x12345678u; // 徘徊先の決定に使う個体内の乱数状態。
    bool hasWanderOrigin_ = false; // 徘徊範囲の中心を初回更新で取得済みか。

    engine::Vector3 thrownAngularVelocity_ = engine::Vector3::kZero;
    engine::Vector3 throwRecoveryStartRotation_ = engine::Vector3::kZero;
    engine::Vector3 throwRecoveryTargetRotation_ = engine::Vector3::kZero;

    float thrownTimer_ = 0.0f; // 投げ飛ばし状態に使う経過秒数。
    float thrownSettleTimer_ = 0.0f; // 投げ飛ばし後の静止判定に使う経過秒数。
    float throwRecoveryRotateTimer_ = 0.0f; // 投げられた姿勢の復元に使う経過秒数。

    float slamImpactCooldownTimer_ = 0.0f; // 叩きつけ命中の再発生までの残り秒数。
    std::int32_t slamImpactCount_ = 0;
    bool isThrowRotationRecovering_ = false;

    bool isDefeatEffectPlaying_ = false;
    bool isDefeatEffectFinished_ = false;
    bool hasSpawnedDefeatCoinDrops_ = false; // 死亡演出の複数フレームでコインを重複生成しないための印。

    std::unique_ptr<AttackTelegraph> attackTelegraph_;

    std::unique_ptr<engine::Object3D> noticeMarkObject_; // 発見マーク用の表示オブジェクトの所有先。
    bool wasTargetDetected_ = false;
    bool bossTargetEngaged_ = false; // ボスが標的を捕捉した状態を維持するための印。

    bool isNoticeReactionActive_ = false;
    NoticeReactionKind noticeReactionKind_ = NoticeReactionKind::kNone;

    float noticeReactionTimer_ = 0.0f; // 発見リアクションが終了するまでの残り秒数。
    float noticeReactionCooldown_ = 0.0f; // 発見リアクションの再発生までの残り秒数。
    float noticeDetectionRange_ = 20.0f; // 発見リアクションを始める距離（ワールド単位）。
    float noticeMarkYaw_ = 0.0f; // 発見マークの水平回転角（ラジアン）。

    engine::Vector3 noticeBaseScale_ = {1.0f, 1.0f, 1.0f};
    engine::Vector3 noticeBaseRotation_ = engine::Vector3::kZero;
    engine::Vector4 noticeBaseColor_ = engine::colors::kWhite;

    float defeatEffectTimer_ = 0.0f;
    float defeatEffectParticleTimer_ = 0.0f;

    engine::Model* hurtFaceModel_ = nullptr; // ModelManagerが所有する被弾中の描画差し替え。
    float damageReactionTimer_ = 0.0f;
    float damageReactionDuration_ = 0.0f;
    float damageReactionStrength_ = 0.0f;
    engine::Vector3 damageReactionLocalDirection_ = {0.0f, 0.0f, -1.0f}; // 被弾変形を押し込む本体ローカル方向。

    engine::Vector3 defeatBasePosition_ = engine::Vector3::kZero;
    engine::Vector3 defeatBaseScale_ = {1.0f, 1.0f, 1.0f};
    engine::Vector4 defeatBaseColor_ = engine::colors::kWhite;
};
