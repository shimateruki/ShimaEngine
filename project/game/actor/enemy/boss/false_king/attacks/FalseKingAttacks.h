#pragma once

#include "game/actor/enemy/boss/false_king/EnemyFalseKingSlime.h"

#include "EffectObject3D.h"

// 偽王本体が段階の時計を進め、各技は予兆・発動・硬直開始の内容を担当する。
class FalseKingAttack {
  public:
    explicit FalseKingAttack(EnemyFalseKingSlime& boss) : boss_(boss) {}
    virtual ~FalseKingAttack() = default;

    // 開始時と発動時に、各段階へ入るフレームに一度だけ呼ぶ。
    virtual void BeginWindup(const EnemyAttackDefinition&) {}
    virtual void BeginActive() {}
    // 硬直へ入ったフレームに一度呼び、発動中の表示物を片付ける。
    virtual void BeginRecovery() {}

    // deltaTime は秒、progress は予兆開始から終了までの0～1。
    virtual void UpdateWindup(float deltaTime, const EnemyAttackDefinition& attack, float progress,
                              const engine::Vector4& warningColor) = 0;
    // targetDirection は標的への方向、velocity はこのフレームに適用する速度。
    virtual void UpdateActive(float deltaTime, const engine::Vector3& targetDirection, engine::Vector3& velocity) = 0;

    // 予兆開始時に地点を決める技は、警告前でも狙いを更新しない。
    virtual bool TracksTargetDuringWindup() const { return true; }
    // 専用の溜め演出を持つ技では、ボス共通の粒子を使わない。
    virtual bool UsesSharedChargeParticles() const { return true; }
    // 予兆中に発生を予約した分を差し引くための、発動時の共有発生番号。
    virtual std::int32_t GetInitialActionIndex() const { return 0; }

  protected:
    EnemyFalseKingSlime& boss_; // 段階の時計、対象、共用する攻撃描画物を所有するボス。
};

// 着弾点と射出口の配置、各槍を発生させる時刻を決める。槍の更新はボス本体が担当する。
class FalseKingCrownLanceRain final : public FalseKingAttack {
  public:
    using FalseKingAttack::FalseKingAttack;

    void BeginWindup(const EnemyAttackDefinition&) override;
    std::int32_t GetInitialActionIndex() const override;
    bool TracksTargetDuringWindup() const override { return false; }
    void UpdateWindup(float deltaTime, const EnemyAttackDefinition& attack, float progress,
                      const engine::Vector4& warningColor) override;
    void UpdateActive(float deltaTime, const engine::Vector3& targetDirection, engine::Vector3& velocity) override;

  private:
    std::int32_t GetCrownLanceCount() const;
};

// 収束する輪の予兆、跳躍、着地直後の命中を扱う。拡大する衝撃波はボス本体へ渡す。
class FalseKingRoyalShockwave final : public FalseKingAttack {
  public:
    using FalseKingAttack::FalseKingAttack;

    void BeginWindup(const EnemyAttackDefinition&) override;
    void BeginActive() override;
    bool UsesSharedChargeParticles() const override { return false; }
    void UpdateWindup(float deltaTime, const EnemyAttackDefinition& attack, float progress,
                      const engine::Vector4& warningColor) override;
    void UpdateActive(float deltaTime, const engine::Vector3& targetDirection, engine::Vector3& velocity) override;

  private:
    friend class EnemyFalseKingSlime; // 共通の描画順、デバッグ表示、戦闘中断時の片付けを本体で維持する。

    /// <summary>ジャンプ着地時の衝撃演出と判定を処理する。</summary>
    void FinishShockwaveLanding();

    std::unique_ptr<engine::Object3D> shockwaveChargeVisual_;
    float shockwaveJumpTimer_ = 0.0f; // 離陸してからの秒数。着地後も本体の反動に使う。
    float shockwaveJumpDuration_ = 0.92f; // 離陸から着地までの秒数。
    float shockwaveJumpHeight_ = 6.4f;
    bool shockwaveLanded_ = false;
};

// 突進の予兆線、各段の移動と接触判定、翼の表示を更新する。
class FalseKingKingRush final : public FalseKingAttack {
  public:
    using FalseKingAttack::FalseKingAttack;

    void BeginActive() override;
    void UpdateWindup(float deltaTime, const EnemyAttackDefinition& attack, float progress,
                      const engine::Vector4& warningColor) override;
    void UpdateActive(float deltaTime, const engine::Vector3& targetDirection, engine::Vector3& velocity) override;

  private:
    friend class EnemyFalseKingSlime; // 共通の描画順、デバッグ表示、戦闘中断時の片付けを本体で維持する。

    /// <summary>指定番号の突進段階を開始する。</summary>
    void BeginRushStep(std::int32_t step);

    std::unique_ptr<engine::Object3D> rushWingsVisual_;
    float rushStepTimer_ = 0.0f; // 現在の突進段の経過秒数。
    float rushStepDuration_ = 0.82f; // 溜めを含む一段分の秒数。
    std::int32_t rushStep_ = 0; // 実行中の突進段。最初の段は0。
    bool rushDamageApplied_ = false;
};

// 放射状の射線を予告して光線を起動する。起動後の回転と命中はボス本体が更新する。
class FalseKingRoyalCross final : public FalseKingAttack {
  public:
    using FalseKingAttack::FalseKingAttack;

    void BeginActive() override;
    void UpdateWindup(float deltaTime, const EnemyAttackDefinition& attack, float progress,
                      const engine::Vector4& warningColor) override;
    void UpdateActive(float deltaTime, const engine::Vector3& targetDirection, engine::Vector3& velocity) override;
};

// 領域の予兆と紋章を表示し、発動後の光線と追加の槍をボス本体へ渡す。
class FalseKingCrownDominion final : public FalseKingAttack {
  public:
    using FalseKingAttack::FalseKingAttack;

    void BeginWindup(const EnemyAttackDefinition&) override;
    void BeginActive() override;
    void UpdateWindup(float deltaTime, const EnemyAttackDefinition& attack, float progress,
                      const engine::Vector4& warningColor) override;
    void UpdateActive(float deltaTime, const engine::Vector3& targetDirection, engine::Vector3& velocity) override;

  private:
    friend class EnemyFalseKingSlime; // 共通の描画順、デバッグ表示、戦闘中断時の片付けを本体で維持する。

    /// <summary>Dominion攻撃に含まれる槍とビームを更新する。</summary>
    void UpdateDominion(float deltaTime);

    std::unique_ptr<engine::Object3D> dominionSigilVisual_;
    float dominionLanceTimer_ = 0.0f; // 追加の槍を呼ぶまでの残り秒数。
};

// 扇形の魔法陣と炎を準備し、炎の前縁に沿って標的への命中を判定する。
class FalseKingUmbraFlame final : public FalseKingAttack {
  public:
    using FalseKingAttack::FalseKingAttack;

    void BeginWindup(const EnemyAttackDefinition& attack) override;
    void BeginActive() override;
    void BeginRecovery() override;
    bool TracksTargetDuringWindup() const override { return false; }
    bool UsesSharedChargeParticles() const override { return false; }
    void UpdateWindup(float deltaTime, const EnemyAttackDefinition& attack, float progress,
                      const engine::Vector4& warningColor) override;
    void UpdateActive(float deltaTime, const engine::Vector3& targetDirection, engine::Vector3& velocity) override;

  private:
    friend class EnemyFalseKingSlime; // 共通の描画順、デバッグ表示、戦闘中断時の片付けを本体で維持する。

    /// <summary>Umbra Flamesの攻撃位置と予告表示を準備する。</summary>
    void PrepareUmbraFlames();
    /// <summary>炎を結ぶ演出と攻撃判定を更新する。</summary>
    void UpdateUmbraFlameNetwork(float deltaTime, bool active);
    /// <summary>Umbra Flamesの地面予告と炎を更新する。</summary>
    void UpdateUmbraFlames(float deltaTime, bool active);

    // 地面の予告印と炎を所有し、全体の経過と発動後の経過・ダメージ間隔を分けて保持する。
    struct UmbraFlamePortal {
        std::unique_ptr<engine::EffectObject3D> sigil;
        std::unique_ptr<engine::Object3D> flame;
        engine::Vector3 groundPosition{};
        float delay = 0.0f;
        float age = 0.0f;
        float activeAge = 0.0f;
        float particleTimer = 0.0f;
        float damageTimer = 0.0f;
    };

    std::vector<UmbraFlamePortal> umbraFlames_;
    std::unique_ptr<engine::EffectObject3D> umbraFlameNetwork_;
    bool umbraFlameFanHit_ = false;
};

// 回転刃の出現位置と軌道、着弾演出、主弾の命中を扱う。
class FalseKingAstralReaver final : public FalseKingAttack {
  public:
    using FalseKingAttack::FalseKingAttack;

    void BeginWindup(const EnemyAttackDefinition&) override;
    void BeginActive() override;
    void BeginRecovery() override;
    bool TracksTargetDuringWindup() const override { return false; }
    bool UsesSharedChargeParticles() const override { return false; }
    void UpdateWindup(float deltaTime, const EnemyAttackDefinition& attack, float progress,
                      const engine::Vector4& warningColor) override;
    void UpdateActive(float deltaTime, const engine::Vector3& targetDirection, engine::Vector3& velocity) override;

  private:
    friend class EnemyFalseKingSlime; // 共通の描画順、デバッグ表示、戦闘中断時の片付けを本体で維持する。

    /// <summary>Astral Reaverの飛翔物と目標演出を準備する。</summary>
    void PrepareAstralReaver();
    /// <summary>Astral Reaverの飛翔、着弾、命中判定を更新する。</summary>
    void UpdateAstralReaver(float deltaTime, bool active);

    // 飛翔エフェクト一組と始終点。launchDelay・flightDuration・trailTimer は秒で扱う。
    struct AstralReaverOrb {
        std::unique_ptr<engine::EffectObject3D> halo;
        std::unique_ptr<engine::EffectObject3D> blade;
        std::unique_ptr<engine::EffectObject3D> arc;
        std::unique_ptr<engine::EffectObject3D> core;
        engine::Vector3 origin{};
        engine::Vector3 destination{};
        float launchDelay = 0.0f;
        float flightDuration = 0.68f;
        float trailTimer = 0.0f;
    };

    std::array<AstralReaverOrb, 3> astralReaverOrbs_;
    std::array<std::unique_ptr<engine::EffectObject3D>, 3> astralReaverImpactRings_;
    std::unique_ptr<engine::EffectObject3D> astralReaverTargetRing_;
    std::unique_ptr<engine::EffectObject3D> astralReaverImpactCore_;
    float astralReaverElapsed_ = 0.0f;
    float astralReaverImpactAge_ = -1.0f; // 主弾が着弾してからの秒数。負値なら未着弾。
    bool astralReaverDamageApplied_ = false;
};

// 上空の術式、大槍の落下と着弾、時間差で広がる範囲攻撃を扱う。
class FalseKingNightfallLances final : public FalseKingAttack {
  public:
    using FalseKingAttack::FalseKingAttack;

    void BeginWindup(const EnemyAttackDefinition&) override;
    void BeginActive() override;
    void BeginRecovery() override;
    bool TracksTargetDuringWindup() const override { return false; }
    bool UsesSharedChargeParticles() const override { return false; }
    void UpdateWindup(float deltaTime, const EnemyAttackDefinition& attack, float progress,
                      const engine::Vector4& warningColor) override;
    void UpdateActive(float deltaTime, const engine::Vector3& targetDirection, engine::Vector3& velocity) override;

  private:
    friend class EnemyFalseKingSlime; // 共通の描画順、デバッグ表示、戦闘中断時の片付けを本体で維持する。

    /// <summary>Nightfall Lancesの大槍と予告演出を準備する。</summary>
    void PrepareNightfallLances();
    /// <summary>Nightfall Lancesの着弾、範囲攻撃、消滅を更新する。</summary>
    void UpdateNightfallLances(float deltaTime, bool active);

    // 大槍の着弾演出を構成する表示部品をまとめて所有し、攻撃終了時の片付けを揃える。
    struct NightfallLancesVisual {
        // 一本の大槍が着地した後、エネルギーを収束させて範囲攻撃を放ちます。
        std::unique_ptr<engine::EffectObject3D> skySigil;
        std::unique_ptr<engine::EffectObject3D> skyCounterSigil;
        std::unique_ptr<engine::EffectObject3D> skyOuterRing;
        std::unique_ptr<engine::EffectObject3D> skyInnerRing;

        std::unique_ptr<engine::EffectObject3D> targetSigil;
        std::unique_ptr<engine::EffectObject3D> targetRing;
        std::unique_ptr<engine::EffectObject3D> innerRing;

        std::unique_ptr<engine::EffectObject3D> spearCore;
        std::unique_ptr<engine::EffectObject3D> spearGlow;
        std::array<std::unique_ptr<engine::EffectObject3D>, 3> barbs;

        std::unique_ptr<engine::EffectObject3D> impactRing;
        std::unique_ptr<engine::EffectObject3D> impactCore;
        std::unique_ptr<engine::EffectObject3D> groundArc;
        std::array<std::unique_ptr<engine::EffectObject3D>, 6> groundLightning;

        std::unique_ptr<engine::EffectObject3D> impactBeam;
        std::unique_ptr<engine::EffectObject3D> impactBeamHalo;
        std::array<std::unique_ptr<engine::EffectObject3D>, 3> impactLightning;

        std::unique_ptr<engine::EffectObject3D> blastRing;
        std::unique_ptr<engine::EffectObject3D> blastShell;

        float activeAge = 0.0f;
        float particleTimer = 0.0f;
        float skyParticleTimer = 0.0f;
        float dissolveParticleTimer = 0.0f;

        bool damageApplied = false;
    };

    NightfallLancesVisual nightfallLances_;
};

// ボスごとに各技の実行状態を保持し、同じボスの次の攻撃でも使う。
struct FalseKingAttackSet {
    explicit FalseKingAttackSet(EnemyFalseKingSlime& boss)
        : crownLanceRain(boss),
          royalShockwave(boss),
          kingRush(boss),
          royalCross(boss),
          crownDominion(boss),
          umbraFlame(boss),
          astralReaver(boss),
          nightfallLances(boss) {}

    FalseKingCrownLanceRain crownLanceRain;
    FalseKingRoyalShockwave royalShockwave;
    FalseKingKingRush kingRush;
    FalseKingRoyalCross royalCross;
    FalseKingCrownDominion crownDominion;
    FalseKingUmbraFlame umbraFlame;
    FalseKingAstralReaver astralReaver;
    FalseKingNightfallLances nightfallLances;
};
